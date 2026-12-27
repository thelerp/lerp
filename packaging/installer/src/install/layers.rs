use super::lifecycle::flip_current_symlink_with_elevation;
use super::{InstallPaths, ReleaseInputs};
use crate::archive::{
    load_manifest_verified, resolve_artifact, unpack_archive_atomic_with_elevation,
};
use crate::config_sync::sync_desktop_configs;
use crate::distro::{find_cmd_in_path, PrivilegeElevator};
use crate::fs_ops::{
    atomic_symlink, atomic_symlink_with_elevation, atomic_write_file, install_elevated_file,
    is_regular_non_symlink_file,
};
use crate::ledger::{
    sha256_bytes, sha256_file, utc_timestamp_compact, validate_version, ConfigMode, InstalledFile,
};
use crate::session::install_user_portal_wiring;
use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

pub(super) const RUNTIME_BIN_LINKS: &[&str] = &[
    // Core compositor & runtime tools
    "Hyprland",
    "start-hyprland",
    "hyprctl",
    "qs",
    "quickshell",
    // Shell, daemons, pool & worker binaries
    "lerp-shell",
    "lerp-shell-ctl",
    "lerp-lock",
    "lerp-settingsd",
    "lerp-config-ctl",
    "lerp-portal",
    "lerp-dialog-fallback",
    "lerp-dev",
    "lerpkit-pool",
    "lerpkit-worker",
    "lerpkit-launch",
    "lerp-thumb-worker",
    // Desktop apps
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

#[allow(clippy::too_many_arguments)]
pub(super) fn resolve_release_inputs(
    manifest_src: Option<&str>,
    local_runtime: Option<&Path>,
    local_desktop: Option<&Path>,
    local_assets: Option<&Path>,
    download_dir: &Path,
    dry_run: bool,
    allow_insecure_http: bool,
    minisign_pubkey: Option<&str>,
    require_signature: bool,
) -> Result<ReleaseInputs, String> {
    let (manifest, manifest_base) = match manifest_src {
        Some(m) => {
            let (parsed, base) =
                load_manifest_verified(m, allow_insecure_http, minisign_pubkey, require_signature)?;
            (Some(parsed), base)
        }
        None => (None, None),
    };
    let runtime = resolve_artifact(
        local_runtime,
        manifest.as_ref().and_then(|m| m.runtime.as_ref()),
        manifest_base.as_deref(),
        download_dir,
        "runtime",
        dry_run,
        allow_insecure_http,
    )?;
    let desktop = resolve_artifact(
        local_desktop,
        manifest.as_ref().and_then(|m| m.desktop.as_ref()),
        manifest_base.as_deref(),
        download_dir,
        "desktop",
        dry_run,
        allow_insecure_http,
    )?;
    let assets = resolve_artifact(
        local_assets,
        manifest.as_ref().and_then(|m| m.assets.as_ref()),
        manifest_base.as_deref(),
        download_dir,
        "assets",
        dry_run,
        allow_insecure_http,
    )?;
    Ok(ReleaseInputs {
        manifest,
        runtime,
        desktop,
        assets,
    })
}

pub(super) fn record_installed_file(files: &mut Vec<InstalledFile>, file: InstalledFile) {
    if let Some(existing) = files.iter_mut().find(|f| f.path == file.path) {
        *existing = file;
    } else {
        files.push(file);
    }
}

pub(super) fn record_installed_symlink(
    files: &mut Vec<InstalledFile>,
    path: PathBuf,
    target: &Path,
) {
    record_installed_file(
        files,
        InstalledFile {
            path,
            sha256: format!("symlink:{}", target.display()),
        },
    );
}

fn is_non_symlink_dir(path: &Path) -> bool {
    fs::symlink_metadata(path).is_ok_and(|m| !m.file_type().is_symlink() && m.is_dir())
}

fn is_non_symlink_existing(path: &Path) -> bool {
    fs::symlink_metadata(path).is_ok_and(|m| !m.file_type().is_symlink())
}

fn init_abi_shims(runtime_dir: &Path) -> Result<(), String> {
    let shim_init = runtime_dir.join("bin/lerp-init-abi-shims");
    if is_regular_non_symlink_file(&shim_init)? {
        let status = Command::new(&shim_init)
            .status()
            .map_err(|e| format!("failed to run {}: {e}", shim_init.display()))?;
        if !status.success() {
            return Err(format!(
                "{} exited with status {status}",
                shim_init.display()
            ));
        }
    }
    Ok(())
}

pub(super) fn prune_symlinks_in_dir<F>(
    dir: &Path,
    mut should_remove: F,
    mut installed_files: Option<&mut Vec<InstalledFile>>,
) -> bool
where
    F: FnMut(&Path, &Path) -> bool,
{
    let mut removed_any = false;
    let Ok(entries) = fs::read_dir(dir) else {
        return false;
    };
    for entry in entries.flatten() {
        let dest = entry.path();
        if !entry.file_type().is_ok_and(|t| t.is_symlink()) {
            continue;
        }
        let Ok(target) = fs::read_link(&dest) else {
            continue;
        };
        if should_remove(&dest, &target) {
            let _ = fs::remove_file(&dest);
            if let Some(files) = installed_files.as_deref_mut() {
                files.retain(|f| f.path != dest);
            }
            removed_any = true;
        }
    }
    removed_any
}

fn prune_stale_symlinks_in_dir(
    dir: &Path,
    target_prefix: &Path,
    required_ext: Option<&str>,
    installed_files: &mut Vec<InstalledFile>,
) -> bool {
    prune_symlinks_in_dir(
        dir,
        |dest, target| {
            required_ext.is_none_or(|ext| dest.extension().and_then(|e| e.to_str()) == Some(ext))
                && target.starts_with(target_prefix)
                && !dest.is_file()
        },
        Some(installed_files),
    )
}

fn wire_share_symlinks(
    src_dir: &Path,
    dest_dir: &Path,
    ext: &str,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<bool, String> {
    let mut changed = false;
    if src_dir.is_dir() {
        fs::create_dir_all(dest_dir)
            .map_err(|e| format!("failed to create {}: {e}", dest_dir.display()))?;
        let entries = fs::read_dir(src_dir)
            .map_err(|e| format!("failed to read {}: {e}", src_dir.display()))?;
        for entry in entries {
            let entry = entry.map_err(|e| e.to_string())?;
            let src = entry.path();
            if src.extension().and_then(|e| e.to_str()) != Some(ext) || !src.is_file() {
                continue;
            }
            let dest = dest_dir.join(entry.file_name());
            if is_non_symlink_dir(&dest) {
                eprintln!(
                    "Warning: {} is a directory; skipping symlink",
                    dest.display()
                );
                continue;
            }
            if is_non_symlink_existing(&dest) && !installed_files.iter().any(|f| f.path == dest) {
                eprintln!(
                    "Warning: {} already exists and is not managed by Lerp; skipping symlink",
                    dest.display()
                );
                continue;
            }
            atomic_symlink(&src, &dest)?;
            record_installed_symlink(installed_files, dest, &src);
            changed = true;
        }
    }
    if prune_stale_symlinks_in_dir(dest_dir, src_dir, Some(ext), installed_files) {
        changed = true;
    }
    Ok(changed)
}

pub(super) fn wire_runtime_links(
    paths: &InstallPaths,
    elevated_prefix: bool,
    elevator: &PrivilegeElevator,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<(), String> {
    let prefix = &paths.prefix;
    let data_home = &paths.data_home;

    let share_link = prefix.join("share");
    if !is_non_symlink_dir(&share_link) {
        let share_target = Path::new("current/share");
        atomic_symlink_with_elevation(share_target, &share_link, elevated_prefix, elevator)?;
        record_installed_symlink(installed_files, share_link, share_target);
    }

    let qml_dest_root = data_home.join("lerp/qml");
    // Remove obsolete pre-refactor flat QML module links/directories so upgrades stay clean.
    for legacy in [
        "LerpCore",
        "SettingsCore",
        "LerpFiles",
        "LerpPlugins",
        "LerpSystem",
        "LerpSettingsBackend",
        "LerpSurfaceKit",
    ] {
        let legacy_path = qml_dest_root.join(legacy);
        if let Ok(meta) = fs::symlink_metadata(&legacy_path) {
            if meta.file_type().is_symlink() {
                let _ = fs::remove_file(&legacy_path);
            } else if meta.is_dir() && legacy_path.join("qmldir").is_file() {
                let _ = fs::remove_dir_all(&legacy_path);
            }
        }
    }
    for mod_name in crate::manifest::qml_modules() {
        let src = prefix.join("current/qml").join(mod_name);
        if src.exists() {
            let dest = qml_dest_root.join(mod_name);
            if is_non_symlink_dir(&dest) {
                eprintln!(
                    "Warning: {} is an existing directory; skipping symlink",
                    dest.display()
                );
                continue;
            }
            if let Some(parent) = dest.parent() {
                fs::create_dir_all(parent)
                    .map_err(|e| format!("create {}: {e}", parent.display()))?;
            }
            atomic_symlink(&src, &dest)?;
            record_installed_symlink(installed_files, dest, &src);
        }
    }

    // Wire LerpKit runtime and compositor binaries into ~/.local/bin.
    let bin_src_dir = prefix.join("current/bin");
    if bin_src_dir.is_dir() {
        let mut created_local_bin = false;
        for name in RUNTIME_BIN_LINKS {
            let src = bin_src_dir.join(name);
            if !src.is_file() {
                continue;
            }
            if !created_local_bin {
                fs::create_dir_all(&paths.local_bin_dir).map_err(|e| {
                    format!("failed to create {}: {e}", paths.local_bin_dir.display())
                })?;
                created_local_bin = true;
            }
            let dest = paths.local_bin_dir.join(name);
            if is_non_symlink_dir(&dest) {
                eprintln!(
                    "Warning: {} is a directory; skipping runtime binary symlink",
                    dest.display()
                );
                continue;
            }
            atomic_symlink(&src, &dest)?;
            record_installed_symlink(installed_files, dest, &src);
        }
    }
    prune_stale_symlinks_in_dir(&paths.local_bin_dir, &bin_src_dir, None, installed_files);

    // Wire user systemd units (e.g. lerpkit-pool.service) from <prefix>/current/share/systemd/user/.
    let systemd_src_dir = prefix.join("current/share/systemd/user");
    let systemd_dest_dir = paths.config_home.join("systemd/user");
    let systemd_changed = wire_share_symlinks(
        &systemd_src_dir,
        &systemd_dest_dir,
        "service",
        installed_files,
    )?;
    if systemd_changed && paths.run_systemctl {
        let _ = Command::new("systemctl")
            .args(["--user", "daemon-reload"])
            .output();
    }

    // Wire .desktop entries from <prefix>/current/share/applications/.
    let apps_src_dir = prefix.join("current/share/applications");
    let apps_dest_dir = data_home.join("applications");
    let _ = wire_share_symlinks(&apps_src_dir, &apps_dest_dir, "desktop", installed_files)?;

    Ok(())
}

pub(super) fn deploy_runtime_layer(
    rt_path: &Path,
    paths: &InstallPaths,
    version: &str,
    elevated_prefix: bool,
    elevator: &PrivilegeElevator,
) -> Result<(), String> {
    validate_version(version)?;
    let rel_runtime = PathBuf::from("releases").join(version).join("runtime");
    let rt_dest = paths.prefix.join(&rel_runtime);
    unpack_archive_atomic_with_elevation(
        rt_path,
        &rt_dest,
        Some(init_abi_shims),
        elevated_prefix,
        elevator,
    )?;
    flip_current_symlink_with_elevation(&paths.prefix, &rel_runtime, elevated_prefix, elevator)
}

pub(super) fn wire_desktop_links(
    dt_dest: &Path,
    paths: &InstallPaths,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<(), String> {
    let bin_src = dt_dest.join("bin");
    let mut linked_desktop_bins = HashSet::new();
    if bin_src.is_dir() {
        fs::create_dir_all(&paths.local_bin_dir)
            .map_err(|e| format!("failed to create {}: {e}", paths.local_bin_dir.display()))?;
        let entries = fs::read_dir(&bin_src)
            .map_err(|e| format!("failed to read {}: {e}", bin_src.display()))?;
        for entry in entries {
            let entry = entry.map_err(|e| e.to_string())?;
            let ty = entry.file_type().map_err(|e| e.to_string())?;
            if ty.is_file() || ty.is_symlink() {
                let src = entry.path();
                let dest = paths.local_bin_dir.join(entry.file_name());
                if is_non_symlink_dir(&dest) {
                    eprintln!(
                        "Warning: {} is a directory; skipping helper symlink",
                        dest.display()
                    );
                    continue;
                }
                atomic_symlink(&src, &dest)?;
                record_installed_symlink(installed_files, dest.clone(), &src);
                linked_desktop_bins.insert(dest);
            }
        }
    }

    // Prune stale desktop helper symlinks from older releases under <prefix>/releases/*/desktop/bin/.
    let releases_root = paths.prefix.join("releases");
    prune_symlinks_in_dir(
        &paths.local_bin_dir,
        |dest, target| {
            !linked_desktop_bins.contains(dest)
                && target.starts_with(&releases_root)
                && target.to_string_lossy().contains("/desktop/bin/")
        },
        Some(installed_files),
    );

    let qs_dir = paths.config_home.join("quickshell");
    let mac_dir = qs_dir.join("Mac");
    let lerp_link = qs_dir.join("Lerp");
    if mac_dir.exists() && fs::symlink_metadata(&lerp_link).is_err() {
        atomic_symlink(Path::new("Mac"), &lerp_link)?;
        record_installed_symlink(installed_files, lerp_link, Path::new("Mac"));
    }

    for (src, name) in [
        (qs_dir.join("Lerp/ui"), "UI"),
        (qs_dir.join("LerpSurfaceKit"), "Look/Surface"),
    ] {
        if src.join("qmldir").is_file() {
            let link = paths.data_home.join("lerp/qml").join(name);
            if !is_non_symlink_dir(&link) {
                if let Some(parent) = link.parent() {
                    fs::create_dir_all(parent)
                        .map_err(|e| format!("create {}: {e}", parent.display()))?;
                }
                atomic_symlink(&src, &link)?;
                record_installed_symlink(installed_files, link, &src);
            }
        }
    }

    Ok(())
}

pub(super) fn seed_default_wallpapers(dt_dest: &Path, wallpapers_dir: &Path) -> Result<(), String> {
    let primary = dt_dest.join("share/lerp/wallpapers");
    let legacy = dt_dest.join("config/quickshell/Mac/assets/wallpapers");
    let src_dir = if primary.is_dir() {
        primary
    } else if legacy.is_dir() {
        legacy
    } else {
        return Ok(());
    };
    fs::create_dir_all(wallpapers_dir)
        .map_err(|e| format!("failed to create {}: {e}", wallpapers_dir.display()))?;
    let entries =
        fs::read_dir(&src_dir).map_err(|e| format!("failed to read {}: {e}", src_dir.display()))?;
    for entry in entries {
        let entry = entry.map_err(|e| e.to_string())?;
        let ty = entry.file_type().map_err(|e| e.to_string())?;
        if !ty.is_file() {
            continue;
        }
        let dest = wallpapers_dir.join(entry.file_name());
        if fs::symlink_metadata(&dest).is_ok() {
            continue;
        }
        let tmp = wallpapers_dir.join(format!(
            ".{}.lerp-tmp.{}",
            entry.file_name().to_string_lossy(),
            std::process::id()
        ));
        fs::copy(entry.path(), &tmp).map_err(|e| {
            format!(
                "failed to copy default wallpaper {} -> {}: {e}",
                entry.path().display(),
                dest.display()
            )
        })?;
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            let _ = fs::set_permissions(&tmp, fs::Permissions::from_mode(0o644));
        }
        fs::rename(&tmp, &dest).map_err(|e| {
            let _ = fs::remove_file(&tmp);
            format!("failed to place default wallpaper {}: {e}", dest.display())
        })?;
    }
    Ok(())
}

pub(super) fn sync_and_record_desktop_configs(
    desktop_dir: &Path,
    paths: &InstallPaths,
    config_mode: ConfigMode,
    backup_prefix: &str,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<Option<PathBuf>, String> {
    let backups_dir = paths.state_dir.join("backups");
    let base_name = format!("{backup_prefix}{}", utc_timestamp_compact());
    let mut backup_root = backups_dir.join(&base_name);
    let mut suffix = 2usize;
    while backup_root.exists() {
        backup_root = backups_dir.join(format!("{base_name}-{suffix}"));
        suffix += 1;
    }
    let sync_res = sync_desktop_configs(
        desktop_dir,
        &paths.config_home,
        &paths.data_home,
        config_mode,
        &backup_root,
    )?;
    for path in sync_res.synced_files {
        let sha256 = sha256_file(&path).unwrap_or_else(|_| "config-file".to_string());
        record_installed_file(installed_files, InstalledFile { path, sha256 });
    }
    Ok(sync_res.backed_up.then_some(backup_root))
}

pub(super) fn deploy_desktop_layer(
    dt_path: &Path,
    paths: &InstallPaths,
    version: &str,
    config_mode: ConfigMode,
    elevated_prefix: bool,
    elevator: &PrivilegeElevator,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<Option<PathBuf>, String> {
    validate_version(version)?;
    let dt_dest = paths.prefix.join("releases").join(version).join("desktop");
    unpack_archive_atomic_with_elevation(dt_path, &dt_dest, None, elevated_prefix, elevator)?;

    let backup =
        sync_and_record_desktop_configs(&dt_dest, paths, config_mode, "", installed_files)?;
    wire_desktop_links(&dt_dest, paths, installed_files)?;
    seed_default_wallpapers(&dt_dest, &paths.wallpapers_dir)?;
    Ok(backup)
}

pub(super) fn deploy_assets_layer(
    assets_path: &Path,
    paths: &InstallPaths,
    version: &str,
    elevated_prefix: bool,
    elevator: &PrivilegeElevator,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<(), String> {
    validate_version(version)?;
    let assets_dest = paths.prefix.join("releases").join(version).join("assets");
    unpack_archive_atomic_with_elevation(
        assets_path,
        &assets_dest,
        None,
        elevated_prefix,
        elevator,
    )?;

    let src_fonts = assets_dest.join("share/fonts");
    if src_fonts.is_dir() {
        let dest_fonts = paths.data_home.join("fonts");
        fs::create_dir_all(&dest_fonts)
            .map_err(|e| format!("failed to create {}: {e}", dest_fonts.display()))?;
        let entries = fs::read_dir(&src_fonts)
            .map_err(|e| format!("failed to read {}: {e}", src_fonts.display()))?;
        for entry in entries {
            let entry = entry.map_err(|e| e.to_string())?;
            let link_name = format!("lerp-{}", entry.file_name().to_string_lossy());
            let dest = dest_fonts.join(link_name);
            if is_non_symlink_existing(&dest) {
                continue;
            }
            let src = entry.path();
            atomic_symlink(&src, &dest)?;
            record_installed_symlink(installed_files, dest, &src);
        }
    }

    let src_icons = assets_dest.join("share/icons");
    if src_icons.is_dir() {
        let dest_icons = paths.data_home.join("icons");
        fs::create_dir_all(&dest_icons)
            .map_err(|e| format!("failed to create {}: {e}", dest_icons.display()))?;
        let entries = fs::read_dir(&src_icons)
            .map_err(|e| format!("failed to read {}: {e}", src_icons.display()))?;
        for entry in entries {
            let entry = entry.map_err(|e| e.to_string())?;
            let dest = dest_icons.join(entry.file_name());
            if is_non_symlink_existing(&dest) {
                continue;
            }
            let src = entry.path();
            atomic_symlink(&src, &dest)?;
            record_installed_symlink(installed_files, dest, &src);
        }
    }

    Ok(())
}

pub(super) fn install_apple_emoji(
    src: &Path,
    data_home: &Path,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<(), String> {
    if !src.is_file() {
        return Err(format!("AppleColorEmoji font not found: {}", src.display()));
    }
    let dest = data_home.join("fonts/apple-emoji/AppleColorEmoji.ttf");
    let bytes = fs::read(src).map_err(|e| format!("failed to read {}: {e}", src.display()))?;
    atomic_write_file(&dest, &bytes, Some(0o644))?;
    let sha256 = sha256_file(&dest)?;
    record_installed_file(installed_files, InstalledFile { path: dest, sha256 });
    Ok(())
}

pub(super) fn refresh_fontconfig_cache(run_fc_cache: bool) {
    if run_fc_cache && find_cmd_in_path("fc-cache").is_some() {
        let _ = Command::new("fc-cache").arg("-f").status();
    }
}

pub(super) fn persist_self_binary(
    paths: &InstallPaths,
    user_only: bool,
    elevator: &PrivilegeElevator,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<(), String> {
    let Ok(exe) = std::env::current_exe() else {
        return Ok(());
    };
    if !exe.is_file() {
        return Ok(());
    }
    let bytes = fs::read(&exe)
        .map_err(|e| format!("failed to read running binary {}: {e}", exe.display()))?;
    let sha256 = sha256_bytes(&bytes);

    let local_dest = paths.local_bin_dir.join("lerp-up");
    let same_local = fs::canonicalize(&exe)
        .ok()
        .zip(fs::canonicalize(&local_dest).ok())
        .is_some_and(|(a, b)| a == b);
    if !same_local {
        atomic_write_file(&local_dest, &bytes, Some(0o755))?;
    }
    record_installed_file(
        installed_files,
        InstalledFile {
            path: local_dest,
            sha256: sha256.clone(),
        },
    );

    if !user_only && !paths.is_usr_read_only() {
        let sys_dest = paths.sys_bin_dir.join("lerp-up");
        let same_sys = fs::canonicalize(&exe)
            .ok()
            .zip(fs::canonicalize(&sys_dest).ok())
            .is_some_and(|(a, b)| a == b);
        if same_sys {
            record_installed_file(
                installed_files,
                InstalledFile {
                    path: sys_dest,
                    sha256,
                },
            );
        } else if let Ok(rec) = install_elevated_file(&sys_dest, &bytes, 0o755, elevator) {
            record_installed_file(installed_files, rec);
        }
    }
    Ok(())
}

pub(super) fn record_user_portal_files(
    paths: &InstallPaths,
    installed_files: &mut Vec<InstalledFile>,
) -> Result<(), String> {
    for path in install_user_portal_wiring(&paths.prefix, &paths.config_home, &paths.data_home)? {
        let sha256 = sha256_file(&path).unwrap_or_else(|_| "portal-file".to_string());
        record_installed_file(installed_files, InstalledFile { path, sha256 });
    }
    Ok(())
}

pub(super) fn seed_vm_shell_defaults(config_home: &Path) -> Result<bool, String> {
    let cfg_path = config_home.join("lerp/config.json");
    if cfg_path.exists() {
        return Ok(false);
    }
    let payload = concat!(
        "{\n",
        "  \"_version\": 1,\n",
        "  \"glass\": {\n",
        "    \"enabled\": true,\n",
        "    \"style\": \"frost\",\n",
        "    \"blurEnabled\": false,\n",
        "    \"liquid\": 0.0,\n",
        "    \"liveWindows\": false\n",
        "  },\n",
        "  \"bar\": {\n",
        "    \"profile\": \"lite\",\n",
        "    \"reduceMotion\": true\n",
        "  }\n",
        "}\n"
    );
    atomic_write_file(&cfg_path, payload.as_bytes(), Some(0o644))?;
    Ok(true)
}
