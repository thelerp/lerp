use super::host_pkgs::{
    compute_missing_packages, find_ghostty_release_asset, ghostty_deb_suffix_from_os_release,
    parse_github_asset_sha256, parse_sha256_manifest_for_file, validate_ghostty_deb_url,
};
use super::layers::{persist_self_binary, seed_default_wallpapers};
use super::lifecycle::{
    cleanup_user_systemd_units, run_channel_get_at, run_channel_set_at, run_rollback_with_context,
    run_uninstall_with_context, run_update_with_context,
};
use super::{run_install_with_context, InstallOptions, InstallPaths, UpdateOptions};
use crate::distro::{
    ImmutableStatus, InitSystem, OsRelease, PrivilegeElevator, ProbeReport, SelinuxMode,
};
use crate::ledger::{ConfigMode, InstallLedger, ReleaseChannel};
use crate::packages::{PackagesCatalog, Profile, Tier};
use std::fs::{self, File};
use std::path::{Path, PathBuf};

struct TempDir(PathBuf);

impl TempDir {
    fn new(name: &str) -> Self {
        let path = std::env::temp_dir().join(format!("{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&path);
        fs::create_dir_all(&path).unwrap();
        Self(path)
    }

    fn path(&self) -> &Path {
        &self.0
    }
}

impl Drop for TempDir {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn make_tar_file(dest_tar: &Path, entries: &[(&str, &str, u32)]) {
    if let Some(p) = dest_tar.parent() {
        fs::create_dir_all(p).unwrap();
    }
    let f = File::create(dest_tar).unwrap();
    let mut builder = tar::Builder::new(f);
    for (path, content, mode) in entries {
        let mut header = tar::Header::new_gnu();
        let bytes = content.as_bytes();
        header.set_size(bytes.len() as u64);
        header.set_mode(*mode);
        header.set_cksum();
        builder.append_data(&mut header, path, bytes).unwrap();
    }
    builder.finish().unwrap();
}

fn fake_probe(root: &Path) -> ProbeReport {
    ProbeReport {
        os_release: OsRelease {
            id: "arch".to_string(),
            id_like: vec![],
            pretty_name: "Arch Linux".to_string(),
            version_id: None,
            variant_id: None,
        },
        distro_key: Some("arch".to_string()),
        distro_family: Some("arch".to_string()),
        package_manager: Some("pacman".to_string()),
        immutable: ImmutableStatus {
            is_immutable: false,
            usr_read_only: false,
            ostree_booted: false,
            reasons: vec![],
        },
        init_system: InitSystem::Systemd,
        selinux: SelinuxMode::Disabled,
        privilege_elevator: PrivilegeElevator::Root,
        glibc_version: Some("2.40".to_string()),
        host_glibcxx_max: Some("GLIBCXX_3.4.33".to_string()),
        display_manager: None,
        conflicting_notification_daemons: vec![],
        existing_hypr_config: Some(root.join("config/hypr")),
        gpu_vendors: vec![],
        capabilities: vec![crate::distro::CapabilityProbe {
            id: "xwayland".to_string(),
            tier: Tier::Required,
            description: "XWayland".to_string(),
            satisfied: true,
            missing_cmds: vec![],
            missing_paths: vec![],
            missing_libs: vec![],
            missing_portals: vec![],
            missing_python_modules: vec![],
            distro_packages: vec!["xorg-xwayland".to_string()],
        }],
    }
}

#[test]
fn install_dry_run_and_lifecycle_update_rollback_uninstall() {
    let tmp = TempDir::new("lerp-up-life-test");
    let root = tmp.path();

    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    fs::create_dir_all(paths.config_home.join("hypr")).unwrap();
    fs::write(
        paths.config_home.join("hypr/hyprland.lua"),
        "# my existing hypr config\n",
    )
    .unwrap();

    let rt_tar_v1 = root.join("artifacts/runtime-v1.tar");
    make_tar_file(
        &rt_tar_v1,
        &[
            ("bin/Hyprland", "#!/bin/sh\necho Hyprland v1\n", 0o755),
            (
                "bin/lerp-init-abi-shims",
                "#!/bin/sh\nmkdir -p \"$(dirname \"$0\")/../abi-shims\"\ntouch \"$(dirname \"$0\")/../abi-shims/.initialized\"\n",
                0o755,
            ),
        ],
    );
    let dt_tar_v1 = root.join("artifacts/desktop-v1.tar");
    make_tar_file(
        &dt_tar_v1,
        &[
            ("config/hypr/hyprland.lua", "-- lerp desktop v1\n", 0o644),
            ("config/lerp/settings.json", "{\"v\":1}\n", 0o644),
        ],
    );

    let dry_opts = InstallOptions {
        local_runtime: Some(rt_tar_v1.clone()),
        local_desktop: Some(dt_tar_v1),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "0.1.0".to_string(),
        prefix: Some(prefix.clone()),
        user_only: false,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: false,
        codecs: false,
        greeter: false,
        dry_run: true,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&dry_opts, &paths, &catalog, &probe).unwrap();
    assert!(!prefix.exists());
    assert!(!paths.ledger_path.exists());

    let mut real_opts = dry_opts.clone();
    real_opts.dry_run = false;
    run_install_with_context(&real_opts, &paths, &catalog, &probe).unwrap();

    assert!(prefix.join("current/bin/Hyprland").is_file());
    assert!(prefix.join("current/abi-shims/.initialized").is_file());
    assert_eq!(
        fs::read_to_string(paths.config_home.join("hypr/hyprland.lua")).unwrap(),
        "# my existing hypr config\n"
    );
    assert_eq!(
        fs::read_to_string(paths.config_home.join("lerp/hypr/hyprland.lua")).unwrap(),
        "-- lerp desktop v1\n"
    );
    assert!(paths.etc_pam_dir.join("lerp-lock").is_file());
    assert!(paths.sys_bin_dir.join("hyprlerp-session").is_file());
    assert!(paths.sys_sessions_dir.join("lerp.desktop").is_file());

    let dt_tar_v2 = root.join("artifacts/desktop-v2.tar");
    make_tar_file(
        &dt_tar_v2,
        &[
            ("config/hypr/hyprland.lua", "-- lerp desktop v2\n", 0o644),
            ("config/lerp/settings.json", "{\"v\":2}\n", 0o644),
        ],
    );
    let upd_opts = UpdateOptions {
        local_runtime: Some(rt_tar_v1),
        local_desktop: Some(dt_tar_v2),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: Some("0.2.0".to_string()),
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd_opts, &paths, &PrivilegeElevator::Root).unwrap();

    let ledger_v2 = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(ledger_v2.version, "0.2.0");
    assert_eq!(ledger_v2.previous_version.as_deref(), Some("0.1.0"));
    assert_eq!(
        fs::read_to_string(paths.config_home.join("lerp/hypr/hyprland.lua")).unwrap(),
        "-- lerp desktop v2\n"
    );
    assert!(fs::symlink_metadata(prefix.join("releases/0.2.0/runtime"))
        .unwrap()
        .file_type()
        .is_symlink());

    run_rollback_with_context(&paths, false, true).unwrap();
    let ledger_rb = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(ledger_rb.version, "0.1.0");
    assert_eq!(
        fs::read_link(prefix.join("current")).unwrap(),
        PathBuf::from("releases/0.1.0/runtime")
    );
    assert_eq!(
        fs::read_to_string(paths.config_home.join("lerp/hypr/hyprland.lua")).unwrap(),
        "-- lerp desktop v1\n"
    );

    run_uninstall_with_context(&paths, true, false, true, &PrivilegeElevator::Root).unwrap();
    assert!(!prefix.join("current").exists());
    assert!(!prefix.join("releases").exists());
    assert!(!paths.etc_pam_dir.join("lerp-lock").exists());
    assert!(!paths.sys_bin_dir.join("hyprlerp-session").exists());
    assert!(!paths.sys_sessions_dir.join("lerp.desktop").exists());
    assert!(!paths.ledger_path.exists());
    assert!(!paths.config_home.join("lerp").exists());
    assert_eq!(
        fs::read_to_string(paths.config_home.join("hypr/hyprland.lua")).unwrap(),
        "# my existing hypr config\n"
    );
}

#[test]
fn merge_mode_creates_backup_and_new_fallback() {
    let tmp = TempDir::new("lerp-up-merge-test");
    let root = tmp.path();

    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let hypr_dir = paths.config_home.join("hypr");
    fs::create_dir_all(hypr_dir.join("conf.d")).unwrap();
    fs::write(
        hypr_dir.join("hyprland.lua"),
        "-- old lerp\n-- >>> Lerp user block >>>\nmy_custom_var = 42\n-- <<< Lerp user block <<<\n",
    )
    .unwrap();
    fs::write(hypr_dir.join("lerp.lua"), "-- old lerp.lua\n").unwrap();
    fs::write(hypr_dir.join("conf.d/99-local.lua"), "-- keep user local\n").unwrap();

    let dt_tar = root.join("desktop-merge.tar");
    make_tar_file(
        &dt_tar,
        &[
            (
                "config/hypr/hyprland.lua",
                "-- new lerp v2\n-- >>> Lerp user block >>>\n-- default\n-- <<< Lerp user block <<<\n",
                0o644,
            ),
            ("config/hypr/lerp.lua", "-- upstream lerp.lua v2\n", 0o644),
            (
                "config/hypr/conf.d/99-local.lua",
                "-- upstream default 99-local\n",
                0o644,
            ),
        ],
    );

    let opts = InstallOptions {
        local_runtime: None,
        local_desktop: Some(dt_tar),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "0.1.0".to_string(),
        prefix: Some(prefix),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Merge,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&opts, &paths, &catalog, &probe).unwrap();

    let merged = fs::read_to_string(hypr_dir.join("hyprland.lua")).unwrap();
    assert!(merged.contains("-- new lerp v2"));
    assert!(merged.contains("my_custom_var = 42"));
    assert!(!merged.contains("-- default"));

    assert_eq!(
        fs::read_to_string(hypr_dir.join("lerp.lua")).unwrap(),
        "-- upstream lerp.lua v2\n"
    );
    assert!(!hypr_dir.join("lerp.lua.new").exists());
    assert_eq!(
        fs::read_to_string(hypr_dir.join("conf.d/99-local.lua")).unwrap(),
        "-- keep user local\n"
    );

    run_uninstall_with_context(&paths, false, false, true, &PrivilegeElevator::Root).unwrap();
    assert_eq!(
        fs::read_to_string(hypr_dir.join("hyprland.lua")).unwrap(),
        "-- old lerp\n-- >>> Lerp user block >>>\nmy_custom_var = 42\n-- <<< Lerp user block <<<\n"
    );
    assert_eq!(
        fs::read_to_string(hypr_dir.join("lerp.lua")).unwrap(),
        "-- old lerp.lua\n"
    );
    assert_eq!(
        fs::read_to_string(hypr_dir.join("conf.d/99-local.lua")).unwrap(),
        "-- keep user local\n"
    );
}

#[test]
fn local_assets_apple_emoji_user_wiring_and_portal_cleanup() {
    let tmp = TempDir::new("lerp-up-assets-portal-test");
    let root = tmp.path();

    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    // Pre-existing user icon directory should NOT be overwritten by assets symlink
    let user_adwaita = paths.data_home.join("icons/Adwaita");
    fs::create_dir_all(&user_adwaita).unwrap();
    fs::write(user_adwaita.join("user-marker"), "keep-me\n").unwrap();

    // Pre-existing user hyprland-portals.conf should NOT be overwritten
    let portals_conf = paths
        .config_home
        .join("xdg-desktop-portal/hyprland-portals.conf");
    fs::create_dir_all(portals_conf.parent().unwrap()).unwrap();
    fs::write(&portals_conf, "[preferred]\ndefault=custom\n").unwrap();

    let rt_tar = root.join("artifacts/runtime.tar");
    make_tar_file(
        &rt_tar,
        &[
            ("bin/Hyprland", "#!/bin/sh\nexit 0\n", 0o755),
            ("share/libinput/99-lerp.quirks", "[Quirk]\n", 0o644),
            ("qml/Lerp/Settings/qmldir", "module SettingsCore\n", 0o644),
            ("qml/Lerp/Files/qmldir", "module LerpFiles\n", 0o644),
            (
                "share/xdg-desktop-portal/portals/hyprland.portal",
                "[portal]\nDBusName=org.freedesktop.impl.portal.desktop.hyprland\n",
                0o644,
            ),
        ],
    );

    let dt_tar = root.join("artifacts/desktop.tar");
    make_tar_file(
        &dt_tar,
        &[
            ("config/hypr/hyprland.lua", "-- isolated\n", 0o644),
            ("config/quickshell/Mac/ui/qmldir", "module UI\n", 0o644),
            ("bin/lerp-start", "#!/bin/sh\necho start\n", 0o755),
            ("bin/lerp-titlebars", "#!/bin/sh\necho decor\n", 0o755),
        ],
    );

    let assets_tar = root.join("artifacts/assets.tar");
    make_tar_file(
        &assets_tar,
        &[
            ("share/fonts/inter/Inter.ttc", "font-bytes", 0o644),
            ("share/fonts/jetbrains-mono/JB.ttf", "mono-bytes", 0o644),
            (
                "share/icons/MacOS-Like-Dark/index.theme",
                "[Icon Theme]\n",
                0o644,
            ),
            ("share/icons/Adwaita/index.theme", "[Icon Theme]\n", 0o644),
        ],
    );

    let emoji_src = root.join("downloads/AppleColorEmoji.ttf");
    fs::create_dir_all(emoji_src.parent().unwrap()).unwrap();
    fs::write(&emoji_src, b"fake-emoji-ttf").unwrap();

    let opts = InstallOptions {
        local_runtime: Some(rt_tar),
        local_desktop: Some(dt_tar),
        local_assets: Some(assets_tar),
        local_apple_emoji: Some(emoji_src),
        manifest: None,
        channel: None,
        version: "1.0.0".to_string(),
        prefix: Some(prefix.clone()),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&opts, &paths, &catalog, &probe).unwrap();

    // Runtime symlinks
    assert_eq!(
        fs::read_link(prefix.join("share")).unwrap(),
        PathBuf::from("current/share")
    );
    assert!(prefix.join("share/libinput/99-lerp.quirks").is_file());
    assert_eq!(
        fs::read_link(paths.data_home.join("lerp/qml/Lerp/Settings")).unwrap(),
        prefix.join("current/qml/Lerp/Settings")
    );
    assert_eq!(
        fs::read_link(paths.data_home.join("lerp/qml/Lerp/Files")).unwrap(),
        prefix.join("current/qml/Lerp/Files")
    );
    assert!(fs::symlink_metadata(paths.data_home.join("lerp/qml/Lerp/System")).is_err());

    // Desktop bin + quickshell/Lerp + UI symlinks
    assert_eq!(
        fs::read_link(paths.local_bin_dir.join("lerp-start")).unwrap(),
        prefix.join("releases/1.0.0/desktop/bin/lerp-start")
    );
    assert_eq!(
        fs::read_link(paths.local_bin_dir.join("lerp-titlebars")).unwrap(),
        prefix.join("releases/1.0.0/desktop/bin/lerp-titlebars")
    );
    assert_eq!(
        fs::read_link(paths.config_home.join("quickshell/Lerp")).unwrap(),
        PathBuf::from("Mac")
    );
    assert_eq!(
        fs::read_link(paths.data_home.join("lerp/qml/UI")).unwrap(),
        paths.config_home.join("quickshell/Lerp/ui")
    );

    // Assets symlinks + preserved non-symlink Adwaita dir + AppleColorEmoji
    assert_eq!(
        fs::read_link(paths.data_home.join("fonts/lerp-inter")).unwrap(),
        prefix.join("releases/1.0.0/assets/share/fonts/inter")
    );
    assert_eq!(
        fs::read_link(paths.data_home.join("fonts/lerp-jetbrains-mono")).unwrap(),
        prefix.join("releases/1.0.0/assets/share/fonts/jetbrains-mono")
    );
    assert_eq!(
        fs::read_link(paths.data_home.join("icons/MacOS-Like-Dark")).unwrap(),
        prefix.join("releases/1.0.0/assets/share/icons/MacOS-Like-Dark")
    );
    assert!(!fs::symlink_metadata(&user_adwaita)
        .unwrap()
        .file_type()
        .is_symlink());
    assert_eq!(
        fs::read_to_string(user_adwaita.join("user-marker")).unwrap(),
        "keep-me\n"
    );
    assert_eq!(
        fs::read(
            paths
                .data_home
                .join("fonts/apple-emoji/AppleColorEmoji.ttf")
        )
        .unwrap(),
        b"fake-emoji-ttf"
    );

    // User portal wiring created even in --user-only mode, existing portals.conf untouched
    let dbus_svc = paths
        .data_home
        .join("dbus-1/services/org.freedesktop.impl.portal.desktop.hyprland.service");
    let systemd_unit = paths
        .config_home
        .join("systemd/user/xdg-desktop-portal-hyprland.service");
    let portal_file = paths
        .data_home
        .join("xdg-desktop-portal/portals/hyprland.portal");
    assert!(dbus_svc.is_file());
    assert!(systemd_unit.is_file());
    assert!(portal_file.is_file());
    let dbus_text = fs::read_to_string(&dbus_svc).unwrap();
    assert!(dbus_text.contains(&format!(
        "Exec={}/current/libexec/xdg-desktop-portal-hyprland",
        prefix.display()
    )));
    let unit_text = fs::read_to_string(&systemd_unit).unwrap();
    assert!(unit_text.contains(&format!(
        "ExecStart={}/current/libexec/xdg-desktop-portal-hyprland",
        prefix.display()
    )));
    assert_eq!(
        fs::read_to_string(&portals_conf).unwrap(),
        "[preferred]\ndefault=custom\n"
    );

    // Uninstall removes all Lerp-managed files/symlinks, keeps user Adwaita & pre-existing portals.conf
    run_uninstall_with_context(&paths, true, false, true, &PrivilegeElevator::Root).unwrap();
    assert!(!prefix.exists());
    assert!(fs::symlink_metadata(paths.local_bin_dir.join("lerp-start")).is_err());
    assert!(fs::symlink_metadata(paths.data_home.join("fonts/lerp-inter")).is_err());
    assert!(fs::symlink_metadata(paths.data_home.join("icons/MacOS-Like-Dark")).is_err());
    assert!(!paths
        .data_home
        .join("fonts/apple-emoji/AppleColorEmoji.ttf")
        .exists());
    assert!(fs::symlink_metadata(paths.config_home.join("quickshell/Lerp")).is_err());
    assert!(fs::symlink_metadata(paths.data_home.join("lerp/qml/UI")).is_err());
    assert!(fs::symlink_metadata(paths.data_home.join("lerp/qml/Lerp/Settings")).is_err());
    assert!(!dbus_svc.exists());
    assert!(!systemd_unit.exists());
    assert!(!portal_file.exists());
    assert_eq!(
        fs::read_to_string(user_adwaita.join("user-marker")).unwrap(),
        "keep-me\n"
    );
    assert_eq!(
        fs::read_to_string(&portals_conf).unwrap(),
        "[preferred]\ndefault=custom\n"
    );
}

#[test]
fn user_portal_wiring_creates_and_cleans_default_portals_conf() {
    let tmp = TempDir::new("lerp-up-portal-default-test");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let opts = InstallOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "1.0.0".to_string(),
        prefix: Some(prefix),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&opts, &paths, &catalog, &probe).unwrap();

    let portals_conf = paths
        .config_home
        .join("xdg-desktop-portal/hyprland-portals.conf");
    let conf_text = fs::read_to_string(&portals_conf).unwrap();
    assert!(conf_text.contains("default=hyprland;gtk"));
    assert!(conf_text.contains("org.freedesktop.impl.portal.ScreenCast=hyprland"));
    assert!(conf_text.contains("org.freedesktop.impl.portal.Screenshot=hyprland"));

    run_uninstall_with_context(&paths, false, false, true, &PrivilegeElevator::Root).unwrap();
    assert!(!portals_conf.exists());
}

#[test]
fn session_script_nvidia_and_isolated_config_generation() {
    let iso = crate::session::render_session_script(Path::new("/opt/lerp"), ConfigMode::Isolated)
        .unwrap();
    assert!(iso.contains("default_prefix='/opt/lerp/current'"));
    assert!(iso.contains("default_config_mode='isolated'"));
    assert!(iso.contains(r#"export PATH="$prefix/bin:/usr/libexec/lerp:$PATH""#));
    assert!(iso.contains(r#"bin_home=${XDG_BIN_HOME:-$HOME/.local/bin}"#));
    assert!(iso.contains(r#"export QML_IMPORT_PATH="#));
    assert!(iso.contains(r#"export XDG_SESSION_TYPE="${XDG_SESSION_TYPE:-wayland}""#));
    assert!(iso.contains(r#"export XDG_CURRENT_DESKTOP="${XDG_CURRENT_DESKTOP:-Hyprland}""#));
    assert!(iso.contains(r#"export XDG_SESSION_DESKTOP="${XDG_SESSION_DESKTOP:-Hyprland}""#));
    assert!(iso.contains(r#"export QT_QPA_PLATFORM="${QT_QPA_PLATFORM:-wayland}""#));
    assert!(iso.contains("MacOS-Like-Dark"));
    assert!(iso.contains("export XCURSOR_THEME=MacOS-Like-Dark"));
    assert!(iso.contains("export HYPRCURSOR_THEME=MacOS-Like-Dark"));
    assert!(iso.contains("export QS_ICON_THEME=MacOS-Like-Dark"));
    assert!(!iso.contains("export XCURSOR_SIZE="));
    assert!(iso.contains("export HYPRCURSOR_SIZE=24"));
    assert!(iso.contains("LERP_FORCE_NVIDIA"));
    assert!(iso.contains("0x10de"));
    assert!(iso.contains(r#"export GBM_BACKEND="${GBM_BACKEND:-nvidia-drm}""#));
    assert!(
        iso.contains(r#"export __GLX_VENDOR_LIBRARY_NAME="${__GLX_VENDOR_LIBRARY_NAME:-nvidia}""#)
    );
    assert!(iso.contains(r#"export LIBVA_DRIVER_NAME="${LIBVA_DRIVER_NAME:-nvidia}""#));
    assert!(iso.contains(r#"export NVD_BACKEND="${NVD_BACKEND:-direct}""#));
    assert!(iso.contains(
        r#"export LERP_HYPR_CONFIG_DIR="${LERP_HYPR_CONFIG_DIR:-${XDG_CONFIG_HOME:-$HOME/.config}/lerp/hypr}""#
    ));
    assert!(iso.contains(r#"-- -c "$LERP_HYPR_CONFIG_DIR/hyprland.lua""#));
    assert!(iso.contains(
        r#"run_compositor "$prefix/bin/Hyprland" -c "$LERP_HYPR_CONFIG_DIR/hyprland.lua""#
    ));
    assert!(iso.contains("cleanup_user_session"));

    let merge =
        crate::session::render_session_script(Path::new("/opt/lerp"), ConfigMode::Merge).unwrap();
    assert!(merge.contains("default_config_mode='merge'"));
    assert!(merge.contains(r#"run_compositor "$prefix/bin/start-hyprland" --no-nixgl --path "$prefix/bin/Hyprland" "$@""#));
    assert!(merge.contains(r#"run_compositor "$prefix/bin/Hyprland" "$@""#));
}

#[test]
fn gpu_vendor_detection_and_vaapi_package_resolution_across_all_distros() {
    use crate::packages::GpuVendor;

    let tmp = TempDir::new("lerp-up-pci-gpu-test");
    let pci = tmp.path();
    let add_pci = |slot: &str, vendor: &str, class: &str| {
        let dir = pci.join(slot);
        fs::create_dir_all(&dir).unwrap();
        fs::write(dir.join("vendor"), format!("{vendor}\n")).unwrap();
        fs::write(dir.join("class"), format!("{class}\n")).unwrap();
    };

    // Non-display Intel PCI devices (host bridge, NIC) must not trigger Intel VA-API.
    add_pci("0000:00:00.0", "0x8086", "0x060000");
    add_pci("0000:00:1f.6", "0x8086", "0x020000");
    assert!(crate::distro::detect_gpu_vendors_in(pci).is_empty());

    add_pci("0000:03:00.0", "0x1002", "0x030000");
    assert_eq!(
        crate::distro::detect_gpu_vendors_in(pci),
        vec![GpuVendor::Amd]
    );

    add_pci("0000:01:00.0", "0x10de", "0x030200");
    assert_eq!(
        crate::distro::detect_gpu_vendors_in(pci),
        vec![GpuVendor::Amd, GpuVendor::Nvidia]
    );

    add_pci("0000:00:02.0", "0x8086", "0x038000");
    assert_eq!(
        crate::distro::detect_gpu_vendors_in(pci),
        vec![GpuVendor::Intel, GpuVendor::Amd, GpuVendor::Nvidia]
    );

    let catalog = PackagesCatalog::load_embedded().unwrap();
    let expected: &[(&str, GpuVendor, &[&str])] = &[
        ("arch", GpuVendor::Intel, &["intel-media-driver"]),
        ("fedora", GpuVendor::Intel, &["libva-intel-media-driver"]),
        ("ubuntu", GpuVendor::Intel, &["intel-media-va-driver"]),
        ("debian", GpuVendor::Intel, &["intel-media-va-driver"]),
        ("opensuse", GpuVendor::Intel, &["intel-media-driver"]),
        ("arch", GpuVendor::Amd, &[]),
        ("fedora", GpuVendor::Amd, &["mesa-va-drivers"]),
        ("ubuntu", GpuVendor::Amd, &["mesa-va-drivers"]),
        ("debian", GpuVendor::Amd, &["mesa-va-drivers"]),
        ("opensuse", GpuVendor::Amd, &["Mesa-libva"]),
        ("arch", GpuVendor::Nvidia, &["libva-nvidia-driver"]),
        ("fedora", GpuVendor::Nvidia, &["libva-nvidia-driver"]),
        ("ubuntu", GpuVendor::Nvidia, &["nvidia-vaapi-driver"]),
        ("debian", GpuVendor::Nvidia, &["nvidia-vaapi-driver"]),
        ("opensuse", GpuVendor::Nvidia, &["libva-nvidia-driver"]),
    ];
    for &(distro, vendor, want) in expected {
        assert_eq!(
            catalog.gpu_vaapi_packages(distro, &[vendor]),
            want,
            "mismatch for {distro}/{vendor}"
        );
    }
    assert_eq!(
        catalog.gpu_vaapi_packages("fedora", &[GpuVendor::Intel, GpuVendor::Nvidia]),
        vec!["libva-intel-media-driver", "libva-nvidia-driver"]
    );

    let mut fake_fedora = fake_probe(pci);
    fake_fedora.distro_key = Some("fedora".to_string());
    fake_fedora.gpu_vendors = vec![GpuVendor::Intel, GpuVendor::Amd];
    let mut fake_spec = catalog.distro("fedora").unwrap().clone();
    fake_spec.query_cmd = vec!["nonexistent-query-tool-for-test".to_string()];
    let missing =
        compute_missing_packages(&fake_fedora, &catalog, "fedora", &fake_spec, Profile::Core);
    assert!(missing.contains(&"libva-intel-media-driver".to_string()));
    assert!(missing.contains(&"mesa-va-drivers".to_string()));

    let rec = catalog
        .capabilities
        .iter()
        .find(|c| c.id == "screen-recording")
        .expect("screen-recording capability missing");
    assert_eq!(rec.tier, Tier::Required);
    for d in ["arch", "fedora", "ubuntu", "debian", "opensuse"] {
        let pkgs = rec.packages_for(d);
        assert!(
            pkgs.iter().any(|p| p == "wf-recorder"),
            "{d} missing wf-recorder"
        );
        assert!(
            pkgs.iter().any(|p| p == "ffmpeg" || p == "ffmpeg-free"),
            "{d} missing ffmpeg"
        );
    }
    for cap in &catalog.capabilities {
        for d in ["arch", "fedora", "ubuntu", "debian", "opensuse"] {
            assert!(
                !cap.packages_for(d)
                    .iter()
                    .any(|p| p.contains("gpu-screen-recorder")),
                "gpu-screen-recorder must not be auto-installed ({}/{d})",
                cap.id
            );
        }
    }
}

#[test]
fn seed_default_wallpapers_copies_missing_and_preserves_existing() {
    let tmp = TempDir::new("lerp-test-wallpapers");
    let dt_dest = tmp.path().join("desktop");
    let src_dir = dt_dest.join("share/lerp/wallpapers");
    fs::create_dir_all(&src_dir).unwrap();
    fs::write(src_dir.join("lerp-dark.jpg"), b"dark-default").unwrap();
    fs::write(src_dir.join("lerp-light.jpg"), b"light-default").unwrap();

    let wp_dir = tmp.path().join("Pictures/Wallpapers");
    fs::create_dir_all(&wp_dir).unwrap();
    fs::write(wp_dir.join("lerp-dark.jpg"), b"user-custom").unwrap();

    seed_default_wallpapers(&dt_dest, &wp_dir).unwrap();

    assert_eq!(
        fs::read(wp_dir.join("lerp-dark.jpg")).unwrap(),
        b"user-custom"
    );
    assert_eq!(
        fs::read(wp_dir.join("lerp-light.jpg")).unwrap(),
        b"light-default"
    );
}

#[test]
fn ghostty_deb_suffix_handles_ubuntu_derivatives_and_debian() {
    // Stock Ubuntu 24.04
    let u24 = "ID=ubuntu\nVERSION_ID=\"24.04\"\nUBUNTU_CODENAME=noble\n";
    assert_eq!(
        ghostty_deb_suffix_from_os_release(Some("ubuntu"), Some("24.04"), u24, "amd64").as_deref(),
        Some("amd64_24.04.deb")
    );

    // Linux Mint 22.1 sets UBUNTU_CODENAME without UBUNTU_VERSION_ID.
    let mint = "ID=linuxmint\nID_LIKE=ubuntu\nVERSION_ID=\"22.1\"\nUBUNTU_CODENAME=noble\n";
    assert_eq!(
        ghostty_deb_suffix_from_os_release(Some("ubuntu"), Some("22.1"), mint, "amd64").as_deref(),
        Some("amd64_24.04.deb")
    );

    // Pop!_OS 24.04 with UBUNTU_VERSION_ID
    let pop = "ID=pop\nID_LIKE=\"ubuntu debian\"\nVERSION_ID=\"24.04\"\nUBUNTU_CODENAME=noble\n";
    assert_eq!(
        ghostty_deb_suffix_from_os_release(Some("ubuntu"), Some("24.04"), pop, "amd64").as_deref(),
        Some("amd64_24.04.deb")
    );

    // Debian 13 (trixie) and Debian 12 (bookworm)
    let deb13 = "ID=debian\nVERSION_ID=\"13\"\nVERSION_CODENAME=trixie\n";
    assert_eq!(
        ghostty_deb_suffix_from_os_release(Some("debian"), Some("13"), deb13, "amd64").as_deref(),
        Some("amd64_trixie.deb")
    );
    let deb12 = "ID=debian\nVERSION_ID=\"12\"\n";
    assert_eq!(
        ghostty_deb_suffix_from_os_release(Some("debian"), Some("12"), deb12, "amd64").as_deref(),
        Some("amd64_bookworm.deb")
    );
}

#[test]
fn persist_self_binary_and_manifest_url_update_fallback() {
    let tmp = TempDir::new("lerp-test-persist-manifest");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let mut paths = InstallPaths::for_test(root, prefix.clone());
    paths.persist_self_binary = true;
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let rt_tar = root.join("artifacts/runtime.tar");
    make_tar_file(&rt_tar, &[("bin/Hyprland", "#!/bin/sh\necho ok\n", 0o755)]);
    let dt_tar = root.join("artifacts/desktop.tar");
    make_tar_file(
        &dt_tar,
        &[("config/lerp/settings.json", "{\"v\":1}\n", 0o644)],
    );
    let manifest_path = root.join("artifacts/release-manifest.json");
    fs::write(
        &manifest_path,
        "{\"version\":\"1.2.3\",\"runtime\":{\"url\":\"runtime.tar\"},\"desktop\":{\"url\":\"desktop.tar\"}}\n",
    )
    .unwrap();

    let opts = InstallOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: Some(manifest_path.to_string_lossy().to_string()),
        channel: None,
        version: "dev".to_string(),
        prefix: Some(prefix.clone()),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&opts, &paths, &catalog, &probe).unwrap();

    let persisted = paths.local_bin_dir.join("lerp-up");
    assert!(
        persisted.is_file(),
        "lerp-up should be persisted to local_bin_dir"
    );

    let ledger = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(
        ledger.manifest_url.as_deref(),
        Some(manifest_path.to_string_lossy().as_ref())
    );

    // Update with no source flags reuses ledger.manifest_url.
    fs::write(
        &manifest_path,
        "{\"version\":\"1.2.4\",\"runtime\":{\"url\":\"runtime.tar\"},\"desktop\":{\"url\":\"desktop.tar\"}}\n",
    )
    .unwrap();
    let upd_opts = UpdateOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: None,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd_opts, &paths, &PrivilegeElevator::Root).unwrap();
    let ledger2 = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(ledger2.version, "1.2.4");

    // Calling persist_self_binary directly is idempotent and installs to sys_bin_dir when !user_only
    let mut files = Vec::new();
    persist_self_binary(&paths, false, &PrivilegeElevator::Root, &mut files).unwrap();
    assert!(files.iter().any(|f| f.path == persisted));
    let sys_persisted = paths.sys_bin_dir.join("lerp-up");
    assert!(
        sys_persisted.is_file(),
        "lerp-up should also be installed to sys_bin_dir"
    );
    assert!(files.iter().any(|f| f.path == sys_persisted));

    // Uninstall removes persisted lerp-up cleanly
    run_uninstall_with_context(&paths, true, false, true, &PrivilegeElevator::Root).unwrap();
    assert!(
        !persisted.exists(),
        "uninstall should remove persisted lerp-up"
    );
}

#[test]
fn immutable_os_fails_fast_with_layering_guidance() {
    let tmp = TempDir::new("lerp-test-immutable");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let mut probe = fake_probe(root);
    probe.distro_key = Some("fedora".to_string());
    probe.package_manager = Some("dnf".to_string());
    probe.immutable = ImmutableStatus {
        is_immutable: true,
        usr_read_only: true,
        ostree_booted: true,
        reasons: vec!["/run/ostree-booted present".to_string()],
    };
    probe.capabilities[0].satisfied = false;
    probe.capabilities[0].distro_packages = vec!["xorg-x11-server-Xwayland".to_string()];

    let opts = InstallOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "1.0.0".to_string(),
        prefix: Some(prefix),
        user_only: false,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: false,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    let err = run_install_with_context(&opts, &paths, &catalog, &probe).unwrap_err();
    assert!(
        err.contains("immutable OS detected"),
        "unexpected err: {err}"
    );
    assert!(
        err.contains("rpm-ostree install"),
        "missing rpm-ostree guidance: {err}"
    );
    assert!(
        err.contains("--skip-packages --user-only"),
        "missing re-run guidance: {err}"
    );
}

#[test]
fn update_preserves_original_backup_dir_and_records_synced_configs_for_uninstall() {
    let tmp = TempDir::new("lerp-test-update-backup-preserve");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let hypr_dir = paths.config_home.join("hypr");
    fs::create_dir_all(&hypr_dir).unwrap();
    fs::write(
        hypr_dir.join("hyprland.lua"),
        "-- pre-lerp original\n-- >>> Lerp user block >>>\nlocal mine = 1\n-- <<< Lerp user block <<<\n",
    )
    .unwrap();

    let dt_v1 = root.join("artifacts/desktop-v1.tar");
    make_tar_file(
        &dt_v1,
        &[(
            "config/hypr/hyprland.lua",
            "-- lerp v1\n-- >>> Lerp user block >>>\n-- default\n-- <<< Lerp user block <<<\n",
            0o644,
        )],
    );
    let opts = InstallOptions {
        local_runtime: None,
        local_desktop: Some(dt_v1),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "1.0.0".to_string(),
        prefix: Some(prefix),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Merge,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&opts, &paths, &catalog, &probe).unwrap();
    let ledger_v1 = InstallLedger::load(&paths.ledger_path).unwrap();
    let original_backup = ledger_v1
        .backup_dir
        .clone()
        .expect("initial install must record pre-Lerp backup_dir");

    let dt_v2 = root.join("artifacts/desktop-v2.tar");
    make_tar_file(
        &dt_v2,
        &[
            (
                "config/hypr/hyprland.lua",
                "-- lerp v2\n-- >>> Lerp user block >>>\n-- default\n-- <<< Lerp user block <<<\n",
                0o644,
            ),
            (
                "config/fontconfig/conf.d/55-lerp-fonts.conf",
                "<fontconfig/>\n",
                0o644,
            ),
        ],
    );
    let upd = UpdateOptions {
        local_runtime: None,
        local_desktop: Some(dt_v2),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: Some("1.1.0".to_string()),
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd, &paths, &PrivilegeElevator::Root).unwrap();
    let ledger_v2 = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(
        ledger_v2.backup_dir,
        Some(original_backup),
        "update must preserve original pre-Lerp backup_dir"
    );
    let new_fc = paths
        .config_home
        .join("fontconfig/conf.d/55-lerp-fonts.conf");
    assert!(new_fc.is_file());
    assert!(
        ledger_v2.installed_files.iter().any(|f| f.path == new_fc),
        "newly synced config must be recorded in installed_files"
    );

    run_uninstall_with_context(&paths, false, false, true, &PrivilegeElevator::Root).unwrap();
    assert!(
        !new_fc.exists(),
        "uninstall must remove newly synced config files"
    );
    assert_eq!(
        fs::read_to_string(hypr_dir.join("hyprland.lua")).unwrap(),
        "-- pre-lerp original\n-- >>> Lerp user block >>>\nlocal mine = 1\n-- <<< Lerp user block <<<\n"
    );
}

#[test]
fn version_traversal_rejected_on_install_and_update() {
    let tmp = TempDir::new("lerp-test-version-trav");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let bad_opts = InstallOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "../../etc".to_string(),
        prefix: Some(prefix.clone()),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: true,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    assert!(run_install_with_context(&bad_opts, &paths, &catalog, &probe).is_err());

    let mut good_opts = bad_opts.clone();
    good_opts.version = "1.0.0".to_string();
    good_opts.dry_run = false;
    run_install_with_context(&good_opts, &paths, &catalog, &probe).unwrap();

    let bad_upd = UpdateOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: Some("../pwn".to_string()),
        dry_run: true,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    assert!(run_update_with_context(&bad_upd, &paths, &PrivilegeElevator::Root).is_err());
}

#[test]
fn ghostty_release_url_and_sha256_verification_rules() {
    let trusted_url =
        "https://github.com/mkasberg/ghostty-ubuntu/releases/download/1.2.3/ghostty_1.2.3_amd64_24.04.deb";
    assert!(validate_ghostty_deb_url(trusted_url).is_ok());
    assert!(validate_ghostty_deb_url(
        "https://objects.githubusercontent.com/github-production/x.deb"
    )
    .is_ok());
    assert!(validate_ghostty_deb_url("https://evil.example.com/ghostty.deb").is_err());
    assert!(
        validate_ghostty_deb_url("https://github.com/other/repo/releases/download/v1/a.deb")
            .is_err()
    );
    assert!(validate_ghostty_deb_url(
        "http://github.com/mkasberg/ghostty-ubuntu/releases/download/1/a.deb"
    )
    .is_err());

    let digest_hex = "a".repeat(64);
    let rels_with_digest = serde_json::json!([{
        "assets": [{
            "name": "ghostty_1.2.3_amd64_24.04.deb",
            "browser_download_url": trusted_url,
            "digest": format!("sha256:{digest_hex}")
        }]
    }]);
    let found = find_ghostty_release_asset(&rels_with_digest, "amd64_24.04.deb").unwrap();
    assert_eq!(found.sha256.as_deref(), Some(digest_hex.as_str()));

    let rels_no_digest = serde_json::json!([{
        "assets": [{
            "name": "ghostty_1.2.3_amd64_24.04.deb",
            "browser_download_url": trusted_url
        }]
    }]);
    let found_none = find_ghostty_release_asset(&rels_no_digest, "amd64_24.04.deb").unwrap();
    assert!(found_none.sha256.is_none());
    assert!(found_none.checksum_url.is_none());

    let rels_evil_host = serde_json::json!([{
        "assets": [{
            "name": "ghostty_1.2.3_amd64_24.04.deb",
            "browser_download_url": "https://attacker.invalid/ghostty_1.2.3_amd64_24.04.deb",
            "digest": format!("sha256:{digest_hex}")
        }]
    }]);
    assert!(find_ghostty_release_asset(&rels_evil_host, "amd64_24.04.deb").is_err());

    let bad_alg = serde_json::json!({ "digest": "md5:1234" });
    assert!(parse_github_asset_sha256(&bad_alg).is_err());

    let sums = format!(
        "{}  ghostty_1.2.3_amd64_24.04.deb\n{}  other.deb\n",
        "b".repeat(64),
        "c".repeat(64)
    );
    assert_eq!(
        parse_sha256_manifest_for_file(&sums, "ghostty_1.2.3_amd64_24.04.deb", false).as_deref(),
        Some("b".repeat(64).as_str())
    );
}

#[test]
fn system_prefix_never_chowns_to_unprivileged_uid() {
    use std::os::unix::fs::PermissionsExt;

    let tmp = TempDir::new("lerp-test-no-user-chown");
    let log_file = tmp.path().join("elev.log");
    let fake_sudo = tmp.path().join("fake-sudo");
    fs::write(
        &fake_sudo,
        format!(
            "#!/bin/sh\nprintf '%s\\n' \"$*\" >> \"{}\"\nexit 0\n",
            log_file.display()
        ),
    )
    .unwrap();
    fs::set_permissions(&fake_sudo, fs::Permissions::from_mode(0o755)).unwrap();

    let elev = PrivilegeElevator::Tool(fake_sudo.to_string_lossy().to_string());
    let target = tmp.path().join("opt/lerp");
    let use_elev = crate::fs_ops::ensure_prefix_dir(&target, false, &elev).unwrap();
    assert!(
        use_elev,
        "non-user-only with Tool elevator must use elevated ops"
    );

    let logged = fs::read_to_string(&log_file).unwrap();
    assert!(logged.contains("mkdir -p -m 0755 --"), "log: {logged}");
    assert!(
        logged.contains("chown -- 0:0"),
        "must chown only to 0:0, log: {logged}"
    );
    if let Some((real_uid, _)) = crate::fs_ops::proc_uids() {
        if real_uid != 0 {
            assert!(
                !logged.contains(&format!("chown -- {real_uid}")),
                "must never chown system prefix to unprivileged uid {real_uid}: {logged}"
            );
        }
    }
}

#[test]
fn update_dry_run_remote_manifest_and_reuse_eisdir_and_same_version_prev() {
    let tmp = TempDir::new("lerp-test-update-edge");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let rt_tar = root.join("artifacts/runtime.tar");
    make_tar_file(&rt_tar, &[("bin/Hyprland", "#!/bin/sh\necho v1\n", 0o755)]);
    let dt_v1 = root.join("artifacts/desktop-v1.tar");
    make_tar_file(
        &dt_v1,
        &[("config/lerp/settings.json", "{\"v\":1}\n", 0o644)],
    );

    let install_opts = InstallOptions {
        local_runtime: Some(rt_tar.clone()),
        local_desktop: Some(dt_v1),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "1.0.0".to_string(),
        prefix: Some(prefix.clone()),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&install_opts, &paths, &catalog, &probe).unwrap();
    let rt_sha = InstallLedger::load(&paths.ledger_path)
        .unwrap()
        .runtime_sha256
        .unwrap();

    // Dry-run update with a remote manifest URL must not fail trying to open the undownloaded file.
    let remote_manifest = root.join("artifacts/remote-manifest.json");
    fs::write(
        &remote_manifest,
        format!(
            "{{\"version\":\"2.0.0\",\"runtime\":{{\"url\":\"https://example.invalid/runtime-2.0.0.tar.zst\",\"sha256\":\"{rt_sha}\"}}}}\n"
        ),
    )
    .unwrap();
    let dry_upd = UpdateOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: Some(remote_manifest.to_string_lossy().to_string()),
        channel: None,
        version: None,
        dry_run: true,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&dry_upd, &paths, &PrivilegeElevator::Root).unwrap();

    // A pre-existing directory at releases/2.0.0/runtime must be replaced cleanly on runtime reuse.
    let stale_rt_dir = prefix.join("releases/2.0.0/runtime");
    fs::create_dir_all(&stale_rt_dir).unwrap();
    fs::write(stale_rt_dir.join("stale-marker"), "old").unwrap();

    let upd_v2 = UpdateOptions {
        local_runtime: Some(rt_tar.clone()),
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: Some("2.0.0".to_string()),
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd_v2, &paths, &PrivilegeElevator::Root).unwrap();
    let ledger_v2 = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(ledger_v2.version, "2.0.0");
    assert_eq!(ledger_v2.previous_version.as_deref(), Some("1.0.0"));
    assert!(fs::symlink_metadata(&stale_rt_dir)
        .unwrap()
        .file_type()
        .is_symlink());

    // Re-updating to the same version must preserve the existing previous_version.
    let upd_same = UpdateOptions {
        local_runtime: Some(rt_tar),
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: Some("2.0.0".to_string()),
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd_same, &paths, &PrivilegeElevator::Root).unwrap();
    let ledger_same = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(ledger_same.version, "2.0.0");
    assert_eq!(
        ledger_same.previous_version.as_deref(),
        Some("1.0.0"),
        "same-version update must preserve prior previous_version instead of setting previous_version == version"
    );
}

#[test]
fn partial_install_writes_ledger_checkpoint_for_uninstall() {
    let tmp = TempDir::new("lerp-test-partial-ledger");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let rt_tar = root.join("artifacts/runtime.tar");
    make_tar_file(&rt_tar, &[("bin/Hyprland", "#!/bin/sh\necho ok\n", 0o755)]);
    // Desktop tarball with wrong SHA-256 sidecar fails AFTER runtime has already deployed.
    let dt_tar = root.join("artifacts/desktop-bad.tar");
    make_tar_file(&dt_tar, &[("config/lerp/settings.json", "{}\n", 0o644)]);
    fs::write(
        format!("{}.sha256", dt_tar.display()),
        format!("{}\n", "0".repeat(64)),
    )
    .unwrap();

    let opts = InstallOptions {
        local_runtime: Some(rt_tar),
        local_desktop: Some(dt_tar),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "1.0.0".to_string(),
        prefix: Some(prefix.clone()),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    assert!(run_install_with_context(&opts, &paths, &catalog, &probe).is_err());
    assert!(
        paths.ledger_path.is_file(),
        "partial install must persist checkpoint ledger.json so uninstall can clean up"
    );

    run_uninstall_with_context(&paths, true, false, true, &PrivilegeElevator::Root).unwrap();
    assert!(!prefix.exists(), "uninstall must clean up partial install");
    assert!(!paths.ledger_path.exists());
}

#[test]
fn channel_get_and_set_persists_and_switches_manifest_url() {
    let tmp = TempDir::new("lerp-test-channel-getset");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let rt_tar = root.join("artifacts/rt.tar");
    make_tar_file(&rt_tar, &[("bin/Hyprland", "#!/bin/sh\necho ok\n", 0o755)]);

    let opts = InstallOptions {
        local_runtime: Some(rt_tar),
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "0.1.0".to_string(),
        prefix: Some(prefix),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&opts, &paths, &catalog, &probe).unwrap();
    assert_eq!(
        run_channel_get_at(&paths.ledger_path).unwrap(),
        ReleaseChannel::Stable
    );

    let switched = run_channel_set_at(&paths.ledger_path, ReleaseChannel::Nightly).unwrap();
    assert_eq!(switched.channel, ReleaseChannel::Nightly);
    assert_eq!(
        switched.manifest_url.as_deref(),
        Some("https://github.com/thelerp/lerp/releases/download/nightly/release-manifest.json")
    );
    assert_eq!(
        run_channel_get_at(&paths.ledger_path).unwrap(),
        ReleaseChannel::Nightly
    );

    let back = run_channel_set_at(&paths.ledger_path, ReleaseChannel::Stable).unwrap();
    assert_eq!(back.channel, ReleaseChannel::Stable);
    assert_eq!(
        back.manifest_url.as_deref(),
        Some("https://github.com/thelerp/lerp/releases/latest/download/release-manifest.json")
    );
}

#[test]
fn install_update_channel_switch_and_rollback_with_manifest_channel() {
    let tmp = TempDir::new("lerp-test-channel-switch");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let rt_v1 = root.join("artifacts/rt-v1.tar");
    make_tar_file(
        &rt_v1,
        &[("bin/Hyprland", "#!/bin/sh\necho stable\n", 0o755)],
    );
    let rt_nightly = root.join("artifacts/rt-nightly.tar");
    make_tar_file(
        &rt_nightly,
        &[("bin/Hyprland", "#!/bin/sh\necho nightly\n", 0o755)],
    );

    let stable_manifest = root.join("artifacts/stable-manifest.json");
    fs::write(
        &stable_manifest,
        format!(
            r#"{{"version":"0.1.0","channel":"stable","runtime":{{"url":"{}"}}}}"#,
            rt_v1.display()
        ),
    )
    .unwrap();
    let nightly_manifest = root.join("artifacts/nightly-manifest.json");
    fs::write(
        &nightly_manifest,
        format!(
            r#"{{"version":"nightly","channel":"nightly","runtime":{{"url":"{}"}}}}"#,
            rt_nightly.display()
        ),
    )
    .unwrap();

    let install_opts = InstallOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: Some(stable_manifest.to_string_lossy().to_string()),
        channel: None,
        version: "dev".to_string(),
        prefix: Some(prefix),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&install_opts, &paths, &catalog, &probe).unwrap();
    let l1 = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(l1.version, "0.1.0");
    assert_eq!(l1.channel, ReleaseChannel::Stable);

    let upd_nightly = UpdateOptions {
        local_runtime: None,
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: Some(nightly_manifest.to_string_lossy().to_string()),
        channel: Some(ReleaseChannel::Nightly),
        version: None,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd_nightly, &paths, &PrivilegeElevator::Root).unwrap();
    let l2 = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(l2.version, "nightly");
    assert_eq!(l2.previous_version.as_deref(), Some("0.1.0"));
    assert_eq!(l2.channel, ReleaseChannel::Nightly);

    run_rollback_with_context(&paths, false, true).unwrap();
    let l3 = InstallLedger::load(&paths.ledger_path).unwrap();
    assert_eq!(l3.version, "0.1.0");
}

#[test]
fn greeter_update_syncs_assets_and_uninstall_removes_current_before_greeter_script() {
    use std::os::unix::fs::PermissionsExt;

    let tmp = TempDir::new("lerp-up-greeter-lifecycle");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let rt_tar = root.join("artifacts/runtime.tar");
    make_tar_file(
        &rt_tar,
        &[
            ("bin/Hyprland", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/greetd", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/agreety", "#!/bin/sh\nexit 0\n", 0o755),
        ],
    );

    let log_file = root.join("greeter-calls.log");
    let greeter_script_v1 = format!(
        "#!/bin/sh\nprintf 'v1 args=%s bundled=%s agreety_exists=%s\\n' \"$*\" \"${{LERP_UNINSTALL_BUNDLED:-}}\" \"$([ -e '{prefix}/current/bin/agreety' ] && echo yes || echo no)\" >> '{log}'\n",
        prefix = prefix.display(),
        log = log_file.display()
    );
    let dt_tar_v1 = root.join("artifacts/desktop-v1.tar");
    make_tar_file(
        &dt_tar_v1,
        &[
            ("config/hypr/hyprland.lua", "-- v1\n", 0o644),
            (
                "share/lerp/greeter/scripts/install.sh",
                &greeter_script_v1,
                0o755,
            ),
        ],
    );

    let install_opts = InstallOptions {
        local_runtime: Some(rt_tar.clone()),
        local_desktop: Some(dt_tar_v1),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "0.1.0".to_string(),
        prefix: Some(prefix.clone()),
        user_only: false,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: false,
        codecs: false,
        greeter: true,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&install_opts, &paths, &catalog, &probe).unwrap();
    assert!(
        InstallLedger::load(&paths.ledger_path)
            .unwrap()
            .greeter_installed
    );

    let greeter_script_v2 = format!(
        "#!/bin/sh\nprintf 'v2 args=%s rt=%s bundled=%s agreety_exists=%s\\n' \"$*\" \"${{LERP_RUNTIME_PREFIX:-}}\" \"${{LERP_UNINSTALL_BUNDLED:-}}\" \"$([ -e '{prefix}/current/bin/agreety' ] && echo yes || echo no)\" >> '{log}'\n",
        prefix = prefix.display(),
        log = log_file.display()
    );
    let dt_tar_v2 = root.join("artifacts/desktop-v2.tar");
    make_tar_file(
        &dt_tar_v2,
        &[
            ("config/hypr/hyprland.lua", "-- v2\n", 0o644),
            (
                "share/lerp/greeter/scripts/install.sh",
                &greeter_script_v2,
                0o755,
            ),
        ],
    );
    let upd_opts = UpdateOptions {
        local_runtime: Some(rt_tar),
        local_desktop: Some(dt_tar_v2),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: Some("0.2.0".to_string()),
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd_opts, &paths, &PrivilegeElevator::Root).unwrap();

    run_uninstall_with_context(&paths, false, false, true, &PrivilegeElevator::Root).unwrap();

    let lines: Vec<String> = fs::read_to_string(&log_file)
        .unwrap()
        .lines()
        .map(str::to_string)
        .collect();
    assert_eq!(lines.len(), 3, "unexpected greeter log lines: {lines:?}");
    assert!(lines[0].starts_with("v1 args="));
    assert!(!lines[0].contains("--theme"));
    assert!(lines[1].starts_with("v2 args="));
    assert!(lines[1].contains("--no-enable"));
    assert!(!lines[1].contains("--theme"));
    assert!(lines[1].contains(&format!("rt={}", prefix.join("current").display())));
    assert_eq!(
        lines[2],
        "v2 args=--uninstall rt= bundled=1 agreety_exists=no".to_string()
    );

    // Verify user systemd cleanup calls stop + daemon-reload.
    let sys_log = root.join("user-systemctl.log");
    let stub_systemctl = root.join("systemctl");
    fs::write(
        &stub_systemctl,
        format!(
            "#!/bin/sh\nprintf '%s\\n' \"$*\" >> '{}'\n",
            sys_log.display()
        ),
    )
    .unwrap();
    fs::set_permissions(&stub_systemctl, fs::Permissions::from_mode(0o755)).unwrap();
    cleanup_user_systemd_units(&stub_systemctl.to_string_lossy());
    let sys_lines: Vec<String> = fs::read_to_string(&sys_log)
        .unwrap()
        .lines()
        .map(str::to_string)
        .collect();
    assert_eq!(
        sys_lines,
        vec![
            "--user stop lerp-portal-globalshortcuts.service".to_string(),
            "--user stop lerpkit-pool.service".to_string(),
            "--user daemon-reload".to_string(),
        ]
    );
}

#[test]
fn runtime_links_systemd_desktop_entries_stale_pruning_and_uninstall() {
    let tmp = TempDir::new("lerp-up-runtime-links");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    // Pre-existing user-owned custom .service and .desktop files must not be clobbered or uninstalled.
    let user_service = paths.config_home.join("systemd/user/custom-user.service");
    fs::create_dir_all(user_service.parent().unwrap()).unwrap();
    fs::write(&user_service, "[Unit]\nDescription=User Service\n").unwrap();

    let user_desktop = paths.data_home.join("applications/org.lerp.Files.desktop");
    fs::create_dir_all(user_desktop.parent().unwrap()).unwrap();
    fs::write(&user_desktop, "[Desktop Entry]\nName=My Custom Files\n").unwrap();

    let v1_bins = [
        "Hyprland",
        "hyprctl",
        "qs",
        "lerp-shell",
        "lerp-shell-ctl",
        "lerp-settingsd",
        "lerp-config-ctl",
        "lerp-portal",
        "lerp-dialog-fallback",
        "lerp-dev",
        "lerpkit-pool",
        "lerpkit-worker",
        "lerpkit-launch",
        "lerp-thumb-worker",
        "lerp-settings",
        "lerp-files",
        "lerp-chooser",
        "lerp-capture",
        "lerp-view",
        "lerp-calc",
        "lerp-edit",
        "lerp-archive",
        "lerp-media",
        "lerp-sysmon",
    ];
    let mut rt_v1_entries: Vec<(String, &'static str, u32)> = v1_bins
        .iter()
        .map(|name| (format!("bin/{name}"), "#!/bin/sh\nexit 0\n", 0o755))
        .collect();
    rt_v1_entries.push((
        "share/systemd/user/lerpkit-pool.service".to_string(),
        "[Unit]\nDescription=LerpKit Pool\n",
        0o644,
    ));
    rt_v1_entries.push((
        "share/systemd/user/lerp-legacy.service".to_string(),
        "[Unit]\nDescription=Legacy\n",
        0o644,
    ));
    rt_v1_entries.push((
        "share/applications/org.lerp.Settings.desktop".to_string(),
        "[Desktop Entry]\nName=Lerp Settings (Runtime)\n",
        0o644,
    ));
    rt_v1_entries.push((
        "share/applications/org.lerp.Files.desktop".to_string(),
        "[Desktop Entry]\nName=Lerp Files (Runtime)\n",
        0o644,
    ));
    rt_v1_entries.push((
        "share/applications/org.lerp.Calculator.desktop".to_string(),
        "[Desktop Entry]\nName=Calculator\n",
        0o644,
    ));
    rt_v1_entries.push((
        "share/applications/org.lerp.OldApp.desktop".to_string(),
        "[Desktop Entry]\nName=OldApp\n",
        0o644,
    ));
    let rt_v1_refs: Vec<(&str, &str, u32)> = rt_v1_entries
        .iter()
        .map(|(p, c, m)| (p.as_str(), *c, *m))
        .collect();

    let rt_tar_v1 = root.join("artifacts/runtime-v1.tar");
    make_tar_file(&rt_tar_v1, &rt_v1_refs);

    let dt_tar_v1 = root.join("artifacts/desktop-v1.tar");
    make_tar_file(
        &dt_tar_v1,
        &[
            ("config/hypr/hyprland.lua", "-- v1\n", 0o644),
            (
                "share/applications/org.lerp.Settings.desktop",
                "[Desktop Entry]\nName=Lerp Settings (Desktop)\n",
                0o644,
            ),
            ("bin/lerp-old-helper", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/lerp-start", "#!/bin/sh\nexit 0\n", 0o755),
        ],
    );

    let install_opts = InstallOptions {
        local_runtime: Some(rt_tar_v1),
        local_desktop: Some(dt_tar_v1),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "1.0.0".to_string(),
        prefix: Some(prefix.clone()),
        user_only: true,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: true,
        codecs: false,
        greeter: false,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&install_opts, &paths, &catalog, &probe).unwrap();

    // Every runtime binary should be symlinked into ~/.local/bin -> <prefix>/current/bin/<name>.
    for name in v1_bins {
        assert_eq!(
            fs::read_link(paths.local_bin_dir.join(name)).unwrap(),
            prefix.join("current/bin").join(name),
            "missing runtime symlink for {name}"
        );
    }
    // User systemd units wired
    assert_eq!(
        fs::read_link(paths.config_home.join("systemd/user/lerpkit-pool.service")).unwrap(),
        prefix.join("current/share/systemd/user/lerpkit-pool.service")
    );
    assert_eq!(
        fs::read_link(paths.config_home.join("systemd/user/lerp-legacy.service")).unwrap(),
        prefix.join("current/share/systemd/user/lerp-legacy.service")
    );
    // Desktop entries wired (runtime symlink supersedes desktop's Settings.desktop; user-owned Files.desktop untouched)
    assert_eq!(
        fs::read_link(
            paths
                .data_home
                .join("applications/org.lerp.Settings.desktop")
        )
        .unwrap(),
        prefix.join("current/share/applications/org.lerp.Settings.desktop")
    );
    assert_eq!(
        fs::read_link(
            paths
                .data_home
                .join("applications/org.lerp.Calculator.desktop")
        )
        .unwrap(),
        prefix.join("current/share/applications/org.lerp.Calculator.desktop")
    );
    assert!(!fs::symlink_metadata(&user_desktop)
        .unwrap()
        .file_type()
        .is_symlink());
    assert_eq!(
        fs::read_to_string(&user_desktop).unwrap(),
        "[Desktop Entry]\nName=My Custom Files\n"
    );

    // Release v2 drops `qs`, `lerp-legacy.service`, `org.lerp.OldApp.desktop`, and `lerp-old-helper`,
    // and adds `org.lerp.MediaPlayer.desktop`.
    let rt_tar_v2 = root.join("artifacts/runtime-v2.tar");
    make_tar_file(
        &rt_tar_v2,
        &[
            ("bin/Hyprland", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/lerp-shell", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/lerpkit-pool", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/lerp-media", "#!/bin/sh\nexit 0\n", 0o755),
            (
                "share/systemd/user/lerpkit-pool.service",
                "[Unit]\nDescription=LerpKit Pool v2\n",
                0o644,
            ),
            (
                "share/applications/org.lerp.Settings.desktop",
                "[Desktop Entry]\nName=Lerp Settings v2\n",
                0o644,
            ),
            (
                "share/applications/org.lerp.MediaPlayer.desktop",
                "[Desktop Entry]\nName=Media Player\n",
                0o644,
            ),
        ],
    );
    let dt_tar_v2 = root.join("artifacts/desktop-v2.tar");
    make_tar_file(
        &dt_tar_v2,
        &[
            ("config/hypr/hyprland.lua", "-- v2\n", 0o644),
            ("bin/lerp-start", "#!/bin/sh\nexit 0\n", 0o755),
        ],
    );

    let upd_opts = UpdateOptions {
        local_runtime: Some(rt_tar_v2),
        local_desktop: Some(dt_tar_v2),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: Some("2.0.0".to_string()),
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd_opts, &paths, &PrivilegeElevator::Root).unwrap();

    // Stale symlinks from v1 must be pruned on update.
    assert!(fs::symlink_metadata(paths.local_bin_dir.join("qs")).is_err());
    assert!(fs::symlink_metadata(paths.local_bin_dir.join("lerp-old-helper")).is_err());
    assert!(
        fs::symlink_metadata(paths.config_home.join("systemd/user/lerp-legacy.service")).is_err()
    );
    assert!(
        fs::symlink_metadata(paths.data_home.join("applications/org.lerp.OldApp.desktop")).is_err()
    );
    assert!(fs::symlink_metadata(
        paths
            .data_home
            .join("applications/org.lerp.Calculator.desktop")
    )
    .is_err());
    // New v2 symlinks are wired cleanly.
    assert_eq!(
        fs::read_link(paths.local_bin_dir.join("lerp-shell")).unwrap(),
        prefix.join("current/bin/lerp-shell")
    );
    assert_eq!(
        fs::read_link(paths.local_bin_dir.join("lerp-media")).unwrap(),
        prefix.join("current/bin/lerp-media")
    );
    assert_eq!(
        fs::read_link(
            paths
                .data_home
                .join("applications/org.lerp.MediaPlayer.desktop")
        )
        .unwrap(),
        prefix.join("current/share/applications/org.lerp.MediaPlayer.desktop")
    );
    assert_eq!(
        fs::read_link(paths.config_home.join("systemd/user/lerpkit-pool.service")).unwrap(),
        prefix.join("current/share/systemd/user/lerpkit-pool.service")
    );

    // Simulate user replacing one previously-linked .desktop file with their own regular file.
    let replaced_desktop = paths
        .data_home
        .join("applications/org.lerp.MediaPlayer.desktop");
    fs::remove_file(&replaced_desktop).unwrap();
    fs::write(&replaced_desktop, "[Desktop Entry]\nName=User Override\n").unwrap();

    // Uninstall removes all Lerp-owned symlinks while preserving user-owned and user-replaced files.
    run_uninstall_with_context(&paths, true, false, true, &PrivilegeElevator::Root).unwrap();
    assert!(fs::symlink_metadata(paths.local_bin_dir.join("lerp-shell")).is_err());
    assert!(fs::symlink_metadata(paths.local_bin_dir.join("lerpkit-pool")).is_err());
    assert!(fs::symlink_metadata(paths.local_bin_dir.join("lerp-start")).is_err());
    assert!(
        fs::symlink_metadata(paths.config_home.join("systemd/user/lerpkit-pool.service")).is_err()
    );
    assert!(fs::symlink_metadata(
        paths
            .data_home
            .join("applications/org.lerp.Settings.desktop")
    )
    .is_err());
    assert_eq!(
        fs::read_to_string(&user_service).unwrap(),
        "[Unit]\nDescription=User Service\n"
    );
    assert_eq!(
        fs::read_to_string(&user_desktop).unwrap(),
        "[Desktop Entry]\nName=My Custom Files\n"
    );
    assert_eq!(
        fs::read_to_string(&replaced_desktop).unwrap(),
        "[Desktop Entry]\nName=User Override\n"
    );
}

#[test]
fn greeter_install_update_and_runtime_only_update() {
    let tmp = TempDir::new("lerp-up-greeter-bin-update");
    let root = tmp.path();
    let prefix = root.join("opt/lerp");
    let paths = InstallPaths::for_test(root, prefix.clone());
    let catalog = PackagesCatalog::load_embedded().unwrap();
    let probe = fake_probe(root);

    let rt_tar_v1 = root.join("artifacts/runtime-v1.tar");
    make_tar_file(
        &rt_tar_v1,
        &[
            ("bin/Hyprland", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/greetd", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/lerp-greeter", "#!/bin/sh\necho greeter-v1\n", 0o755),
        ],
    );

    let log_file = root.join("greeter.log");
    let greeter_script = format!(
        "#!/bin/sh\nprintf 'args=%s\\n' \"$*\" >> '{}'\n",
        log_file.display()
    );
    let dt_tar_v1 = root.join("artifacts/desktop-v1.tar");
    make_tar_file(
        &dt_tar_v1,
        &[
            ("config/hypr/hyprland.lua", "-- v1\n", 0o644),
            (
                "share/lerp/greeter/scripts/install.sh",
                &greeter_script,
                0o755,
            ),
        ],
    );

    let inter_src_dir = paths.data_home.join("fonts/inter");
    fs::create_dir_all(&inter_src_dir).unwrap();
    fs::write(inter_src_dir.join("InterVariable.ttf"), b"inter-v1").unwrap();
    fs::write(
        inter_src_dir.join("InterVariable-Italic.ttf"),
        b"inter-italic-v1",
    )
    .unwrap();

    let install_opts = InstallOptions {
        local_runtime: Some(rt_tar_v1),
        local_desktop: Some(dt_tar_v1),
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: "1.0.0".to_string(),
        prefix: Some(prefix.clone()),
        user_only: false,
        profile: Profile::Core,
        config_mode: ConfigMode::Isolated,
        skip_packages: true,
        skip_session: false,
        codecs: false,
        greeter: true,
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_install_with_context(&install_opts, &paths, &catalog, &probe).unwrap();

    // /usr/local/bin/lerp-greeter (paths.sys_bin_dir) must be symlinked to <prefix>/current/bin/lerp-greeter.
    let expected_greeter_bin = prefix.join("current/bin/lerp-greeter");
    assert_eq!(
        fs::read_link(paths.sys_bin_dir.join("lerp-greeter")).unwrap(),
        expected_greeter_bin
    );
    assert_eq!(
        fs::read(paths.greeter_fonts_dir.join("InterVariable.ttf")).unwrap(),
        b"inter-v1"
    );
    assert_eq!(
        fs::read(paths.greeter_fonts_dir.join("InterVariable-Italic.ttf")).unwrap(),
        b"inter-italic-v1"
    );

    // Update InterVariable.ttf before running update to verify greeter font refresh.
    fs::write(inter_src_dir.join("InterVariable.ttf"), b"inter-v2").unwrap();

    // Runtime-only update (no new desktop tarball) must still re-sync greeter cleanly using fallback script.
    let rt_tar_v2 = root.join("artifacts/runtime-v2.tar");
    make_tar_file(
        &rt_tar_v2,
        &[
            ("bin/Hyprland", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/greetd", "#!/bin/sh\nexit 0\n", 0o755),
            ("bin/lerp-greeter", "#!/bin/sh\necho greeter-v2\n", 0o755),
        ],
    );
    let upd_opts = UpdateOptions {
        local_runtime: Some(rt_tar_v2),
        local_desktop: None,
        local_assets: None,
        local_apple_emoji: None,
        manifest: None,
        channel: None,
        version: Some("1.1.0".to_string()),
        dry_run: false,
        allow_insecure_http: false,
        require_signature: false,
        minisign_pubkey: None,
        yes: true,
    };
    run_update_with_context(&upd_opts, &paths, &PrivilegeElevator::Root).unwrap();
    assert_eq!(
        fs::read_link(paths.sys_bin_dir.join("lerp-greeter")).unwrap(),
        expected_greeter_bin
    );
    assert!(fs::read_to_string(paths.sys_bin_dir.join("lerp-greeter"))
        .unwrap()
        .contains("greeter-v2"));
    assert_eq!(
        fs::read(paths.greeter_fonts_dir.join("InterVariable.ttf")).unwrap(),
        b"inter-v2"
    );

    run_uninstall_with_context(&paths, false, false, true, &PrivilegeElevator::Root).unwrap();
    assert!(!paths.greeter_fonts_dir.exists());

    let lines: Vec<String> = fs::read_to_string(&log_file)
        .unwrap()
        .lines()
        .map(str::to_string)
        .collect();
    assert_eq!(lines.len(), 3, "unexpected greeter log: {lines:?}");
    let expected_flag = format!("--greeter-bin {}", expected_greeter_bin.display());
    assert!(
        lines[0].contains(&expected_flag),
        "install missing --greeter-bin: {}",
        lines[0]
    );
    assert!(
        !lines[0].contains("--theme"),
        "greeter install must not pass --theme: {}",
        lines[0]
    );
    assert!(
        lines[1].contains(&expected_flag) && lines[1].contains("--no-enable"),
        "update missing --greeter-bin/--no-enable: {}",
        lines[1]
    );
    assert!(
        !lines[1].contains("--theme"),
        "greeter update must not pass --theme: {}",
        lines[1]
    );
    assert_eq!(lines[2], "args=--uninstall");
}
