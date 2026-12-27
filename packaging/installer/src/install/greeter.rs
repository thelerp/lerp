use super::host_pkgs::install_host_packages;
use super::InstallPaths;
use crate::distro::{
    detect_selinux, find_cmd_in_path, is_executable, PrivilegeElevator, SelinuxMode,
};
use crate::fs_ops::{
    atomic_symlink_with_elevation, install_elevated_file, is_regular_non_symlink_file,
    prefix_needs_elevation, remove_dir_with_elevation, remove_path_with_elevation,
    run_elevated_cmd,
};
use crate::ledger::validate_version;
use crate::packages::DistroSpec;
use crate::session::run_restorecon_paths;
use std::collections::HashSet;
use std::ffi::OsString;
use std::fs;
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

const SYSTEM_GREETLERP_UNIT: &str = "/usr/lib/systemd/system/greetlerp.service";
const ETC_GREETLERP_UNIT: &str = "/etc/systemd/system/greetlerp.service";
pub(super) const DEFAULT_GREETER_FONTS_DIR: &str = "/usr/local/share/fonts/lerp-greeter";

pub(super) fn bundled_greetd_path(prefix: &Path) -> Option<PathBuf> {
    let cand = prefix.join("current/bin/greetd");
    if is_executable(&cand) {
        Some(cand)
    } else {
        None
    }
}

pub(super) fn bundled_greeter_bin_path(prefix: &Path) -> Option<PathBuf> {
    let cand = prefix.join("current/bin/lerp-greeter");
    if is_executable(&cand) {
        Some(cand)
    } else {
        None
    }
}

pub(super) fn greeter_restorecon_paths(
    sys_bin_dir: &Path,
    greeter_fonts_dir: &Path,
) -> Vec<PathBuf> {
    vec![
        PathBuf::from("/usr/share/lerp-greeter"),
        PathBuf::from("/etc/greetd"),
        PathBuf::from("/var/lib/lerp-greeter"),
        PathBuf::from("/var/cache/lerp-greeter"),
        greeter_fonts_dir.to_path_buf(),
        sys_bin_dir.join("lerp-greeter"),
        sys_bin_dir.join("lerp-greeter-session"),
        sys_bin_dir.join("lerp-greeter-run"),
        sys_bin_dir.join("lerp-greeter-sync"),
    ]
}

fn is_greeter_font_file(path: &Path) -> bool {
    path.is_file()
        && path
            .extension()
            .and_then(|e| e.to_str())
            .is_some_and(|ext| {
                ext.eq_ignore_ascii_case("ttf")
                    || ext.eq_ignore_ascii_case("otf")
                    || ext.eq_ignore_ascii_case("ttc")
            })
}

fn collect_greeter_font_sources(data_home: &Path) -> Vec<PathBuf> {
    for candidate in [
        data_home.join("fonts/inter"),
        data_home.join("fonts/lerp-inter"),
    ] {
        let Ok(entries) = fs::read_dir(&candidate) else {
            continue;
        };
        let mut fonts: Vec<PathBuf> = entries
            .flatten()
            .map(|e| e.path())
            .filter(|p| is_greeter_font_file(p))
            .collect();
        fonts.sort();
        if !fonts.is_empty() {
            return fonts;
        }
    }
    Vec::new()
}

fn refresh_greeter_font_cache(
    fonts_target_dir: Option<&Path>,
    needs_elevation: bool,
    run_fc_cache: bool,
    elevator: &PrivilegeElevator,
) {
    if !run_fc_cache || find_cmd_in_path("fc-cache").is_none() {
        return;
    }
    let args: Vec<String> = match fonts_target_dir {
        Some(dir) => vec!["-f".to_string(), dir.to_string_lossy().into_owned()],
        None => vec!["-f".to_string()],
    };
    let arg_refs: Vec<&str> = args.iter().map(String::as_str).collect();
    if !needs_elevation {
        let _ = Command::new("fc-cache").args(&arg_refs).status();
    } else if run_elevated_cmd(elevator, "fc-cache", &arg_refs).is_err() {
        let _ = Command::new("fc-cache").args(&arg_refs).status();
    }
}

pub(super) fn sync_greeter_fonts(
    data_home: &Path,
    fonts_target_dir: &Path,
    run_fc_cache: bool,
    elevator: &PrivilegeElevator,
) -> Result<bool, String> {
    let sources = collect_greeter_font_sources(data_home);
    if sources.is_empty() {
        return Ok(false);
    }

    let elevated = prefix_needs_elevation(fonts_target_dir, false, elevator);
    if elevated {
        let dir_str = fonts_target_dir.to_string_lossy();
        run_elevated_cmd(elevator, "mkdir", &["-p", "-m", "0755", "--", &dir_str])?;
        run_elevated_cmd(elevator, "chmod", &["--", "0755", &dir_str])?;
    } else {
        fs::create_dir_all(fonts_target_dir)
            .map_err(|e| format!("failed to create {}: {e}", fonts_target_dir.display()))?;
        fs::set_permissions(fonts_target_dir, fs::Permissions::from_mode(0o755)).map_err(|e| {
            format!(
                "failed to set permissions on {}: {e}",
                fonts_target_dir.display()
            )
        })?;
    }

    let mut installed_names = HashSet::new();
    for src in &sources {
        let Some(name) = src.file_name() else {
            continue;
        };
        let bytes = fs::read(src).map_err(|e| format!("failed to read {}: {e}", src.display()))?;
        let dest = fonts_target_dir.join(name);
        install_elevated_file(&dest, &bytes, 0o644, elevator)?;
        installed_names.insert(name.to_os_string());
    }

    if let Ok(entries) = fs::read_dir(fonts_target_dir) {
        for entry in entries.flatten() {
            let path = entry.path();
            if is_greeter_font_file(&path) && !installed_names.contains(&entry.file_name()) {
                let _ = remove_path_with_elevation(&path, elevator);
            }
        }
    }

    refresh_greeter_font_cache(Some(fonts_target_dir), elevated, run_fc_cache, elevator);
    Ok(true)
}

pub(super) fn remove_greeter_fonts(
    fonts_target_dir: &Path,
    run_fc_cache: bool,
    elevator: &PrivilegeElevator,
) {
    if fs::symlink_metadata(fonts_target_dir).is_ok() {
        let elevated = prefix_needs_elevation(fonts_target_dir, false, elevator);
        if let Err(e) = remove_dir_with_elevation(fonts_target_dir, elevator) {
            eprintln!(
                "Warning: failed removing greeter fonts dir {}: {e}",
                fonts_target_dir.display()
            );
            return;
        }
        refresh_greeter_font_cache(None, elevated, run_fc_cache, elevator);
    }
}

pub(super) fn build_greeter_install_args(prefix: &Path, no_enable: bool) -> Vec<OsString> {
    let mut args = Vec::new();
    if let Some(greeter_bin) = bundled_greeter_bin_path(prefix) {
        args.push(OsString::from("--greeter-bin"));
        args.push(greeter_bin.into_os_string());
    }
    if no_enable {
        args.push(OsString::from("--no-enable"));
    }
    args
}

fn wire_greeter_binary_symlink(
    prefix: &Path,
    sys_bin_dir: &Path,
    elevator: &PrivilegeElevator,
) -> Result<(), String> {
    let Some(greeter_bin) = bundled_greeter_bin_path(prefix) else {
        return Ok(());
    };
    let dest = sys_bin_dir.join("lerp-greeter");
    let elevated = prefix_needs_elevation(sys_bin_dir, false, elevator);
    atomic_symlink_with_elevation(&greeter_bin, &dest, elevated, elevator)
}

pub(super) fn has_greetd_binary(prefix: &Path) -> bool {
    bundled_greetd_path(prefix).is_some()
        || is_executable(Path::new("/usr/lib/greetlerp/bin/greetd"))
        || find_cmd_in_path("greetd").is_some()
        || is_executable(Path::new("/usr/sbin/greetd"))
        || is_executable(Path::new("/sbin/greetd"))
}

pub(super) fn greeter_systemd_unit(prefix: &Path) -> &'static str {
    greeter_systemd_unit_at(prefix, Path::new(SYSTEM_GREETLERP_UNIT))
}

pub(super) fn greeter_systemd_unit_at(prefix: &Path, system_greetlerp_unit: &Path) -> &'static str {
    if bundled_greetd_path(prefix).is_some() || system_greetlerp_unit.exists() {
        "greetlerp.service"
    } else {
        "greetd.service"
    }
}

pub(super) fn format_greeter_dm_notice(dm: &str, greeter_unit: &str) -> Option<String> {
    let dm_lower = dm.to_ascii_lowercase();
    let already_active = if greeter_unit == "greetlerp.service" {
        dm_lower.contains("greetlerp")
    } else {
        dm_lower.contains("greetd")
    };
    if already_active {
        return None;
    }
    let unit = if dm.ends_with(".service") {
        dm.to_string()
    } else {
        format!("{dm}.service")
    };
    let name = greeter_unit.trim_end_matches(".service");
    Some(format!(
        "\nNotice: existing display manager detected ({unit}); {name} was installed but NOT enabled.\nTo switch to the Lerp login screen, run:\n  sudo systemctl disable {unit} && sudo systemctl enable {greeter_unit}\nThen reboot to switch cleanly (do not use --now from an active desktop session)."
    ))
}

fn run_greeter_install_script(
    prefix: &Path,
    script_path: &Path,
    icons_src: Option<&Path>,
    no_enable: bool,
) -> Result<(), String> {
    let mut cmd = Command::new("bash");
    cmd.arg(script_path)
        .env("LERP_RUNTIME_PREFIX", prefix.join("current"));
    if let Some(src) = icons_src {
        cmd.env("LERP_GREETER_ICONS_SRC", src);
    }
    cmd.args(build_greeter_install_args(prefix, no_enable));
    let status = cmd.status().map_err(|e| {
        format!(
            "failed to launch greeter installer {}: {e}",
            script_path.display()
        )
    })?;
    if !status.success() {
        return Err(format!(
            "greeter installer failed with status {}",
            status.code().unwrap_or(1)
        ));
    }
    Ok(())
}

fn run_greeter_sync_if_non_root(sys_bin_dir: &Path, elevator: &PrivilegeElevator) {
    // Mirror the calling user's wallpaper and appearance when running as a regular user.
    let is_root = matches!(elevator, PrivilegeElevator::Root);
    let sync_bin = sys_bin_dir.join("lerp-greeter-sync");
    if !is_root && is_regular_non_symlink_file(&sync_bin).unwrap_or(false) {
        let _ = Command::new(sync_bin).status();
    }
}

pub(super) fn install_bundled_greeter(
    paths: &InstallPaths,
    script_path: &Path,
    distro_spec: &DistroSpec,
    skip_packages: bool,
    elevator: &PrivilegeElevator,
    installed_packages: &mut Vec<String>,
) -> Result<(), String> {
    if !is_regular_non_symlink_file(script_path)? {
        return Err(format!(
            "greeter installer script is missing or not a regular file: {}",
            script_path.display()
        ));
    }
    if !has_greetd_binary(&paths.prefix) && !skip_packages {
        let pkg = vec!["greetd".to_string()];
        install_host_packages(distro_spec, &pkg, elevator)?;
        installed_packages.push("greetd".to_string());
    }

    let icons_opt = script_path
        .ancestors()
        .nth(5)
        .map(|rel| rel.join("assets/share/icons/MacOS-Like-Dark"))
        .filter(|p| p.is_dir());
    run_greeter_install_script(
        &paths.prefix,
        script_path,
        icons_opt.as_deref(),
        !Path::new("/run/systemd/system").is_dir(),
    )?;
    wire_greeter_binary_symlink(&paths.prefix, &paths.sys_bin_dir, elevator)?;
    sync_greeter_fonts(
        &paths.data_home,
        &paths.greeter_fonts_dir,
        paths.run_fc_cache,
        elevator,
    )?;
    run_greeter_sync_if_non_root(&paths.sys_bin_dir, elevator);
    Ok(())
}

fn resolve_greeter_desktop_dir(
    prefix: &Path,
    version: &str,
    fallback_version: Option<&str>,
) -> Result<Option<PathBuf>, String> {
    validate_version(version)?;
    let primary_script = prefix
        .join("releases")
        .join(version)
        .join("desktop/share/lerp/greeter/scripts/install.sh");
    if is_regular_non_symlink_file(&primary_script)? {
        return Ok(Some(primary_script));
    }
    if let Some(prev) = fallback_version {
        if prev != version && validate_version(prev).is_ok() {
            let prev_script = prefix
                .join("releases")
                .join(prev)
                .join("desktop/share/lerp/greeter/scripts/install.sh");
            if is_regular_non_symlink_file(&prev_script)? {
                return Ok(Some(prev_script));
            }
        }
    }
    Ok(None)
}

pub(super) fn update_bundled_greeter(
    paths: &InstallPaths,
    version: &str,
    fallback_version: Option<&str>,
    elevator: &PrivilegeElevator,
) {
    let icons_src = paths
        .prefix
        .join("releases")
        .join(version)
        .join("assets/share/icons/MacOS-Like-Dark");
    let icons_opt = icons_src.is_dir().then_some(icons_src.as_path());
    let ran_script = match resolve_greeter_desktop_dir(&paths.prefix, version, fallback_version) {
        Ok(Some(greeter_script)) => {
            if let Err(e) =
                run_greeter_install_script(&paths.prefix, &greeter_script, icons_opt, true)
            {
                eprintln!("Warning: failed updating greeter assets ({e})");
                return;
            }
            true
        }
        Ok(None) => false,
        Err(e) => {
            eprintln!("Warning: skipping greeter update ({e})");
            return;
        }
    };

    if let Err(e) = wire_greeter_binary_symlink(&paths.prefix, &paths.sys_bin_dir, elevator) {
        eprintln!("Warning: failed symlinking lerp-greeter ({e})");
    }
    if let Err(e) = sync_greeter_fonts(
        &paths.data_home,
        &paths.greeter_fonts_dir,
        paths.run_fc_cache,
        elevator,
    ) {
        eprintln!("Warning: failed syncing greeter fonts ({e})");
    }
    if matches!(
        detect_selinux(),
        SelinuxMode::Enforcing | SelinuxMode::Permissive
    ) {
        let restore_paths = if ran_script {
            greeter_restorecon_paths(&paths.sys_bin_dir, &paths.greeter_fonts_dir)
        } else {
            vec![
                paths.sys_bin_dir.join("lerp-greeter"),
                paths.greeter_fonts_dir.clone(),
            ]
        };
        run_restorecon_paths(&restore_paths, elevator);
    }
    if ran_script {
        run_greeter_sync_if_non_root(&paths.sys_bin_dir, elevator);
    }
}

pub(super) fn uninstall_bundled_greeter(
    paths: &InstallPaths,
    version: &str,
    fallback_version: Option<&str>,
    had_bundled_greetd: bool,
    elevator: &PrivilegeElevator,
) {
    uninstall_bundled_greeter_inner(
        &paths.prefix,
        version,
        fallback_version,
        paths.run_systemctl && Path::new("/run/systemd/system").is_dir(),
        had_bundled_greetd,
        Path::new(ETC_GREETLERP_UNIT),
        "systemctl",
        &paths.greeter_fonts_dir,
        paths.run_fc_cache,
        elevator,
    );
}

#[allow(clippy::too_many_arguments)]
pub(super) fn uninstall_bundled_greeter_inner(
    prefix: &Path,
    version: &str,
    fallback_version: Option<&str>,
    has_systemd_runtime: bool,
    had_bundled_greetd: bool,
    etc_greetlerp_unit: &Path,
    systemctl_bin: &str,
    greeter_fonts_dir: &Path,
    run_fc_cache: bool,
    elevator: &PrivilegeElevator,
) {
    if let Err(e) = validate_version(version) {
        eprintln!("Warning: skipping greeter uninstall due to invalid version ({e})");
        return;
    }

    if has_systemd_runtime && (had_bundled_greetd || etc_greetlerp_unit.exists()) {
        // Disable before install.sh deletes /etc/systemd/system/greetlerp.service so display-manager.service symlink is cleaned up.
        let _ = run_elevated_cmd(elevator, systemctl_bin, &["disable", "greetlerp.service"]);
    }

    match resolve_greeter_desktop_dir(prefix, version, fallback_version) {
        Ok(Some(greeter_script)) => {
            let status = Command::new("bash")
                .arg(&greeter_script)
                .arg("--uninstall")
                .env("LERP_UNINSTALL_BUNDLED", "1")
                .stdin(Stdio::null())
                .status();
            if let Err(e) = status {
                eprintln!("Warning: failed running greeter uninstall ({e})");
            }
        }
        Ok(None) => {}
        Err(e) => eprintln!("Warning: skipping greeter uninstall ({e})"),
    }

    remove_greeter_fonts(greeter_fonts_dir, run_fc_cache, elevator);

    if has_systemd_runtime {
        let _ = run_elevated_cmd(elevator, systemctl_bin, &["daemon-reload"]);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;
    use std::os::unix::fs::PermissionsExt;

    #[test]
    fn bundled_greetd_is_detected_under_prefix() {
        let dir = std::env::temp_dir().join(format!("lerp-up-greetd-test-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        let bin = dir.join("current/bin/greetd");
        fs::create_dir_all(bin.parent().unwrap()).unwrap();
        fs::write(&bin, "#!/bin/sh\nexit 0\n").unwrap();
        fs::set_permissions(&bin, fs::Permissions::from_mode(0o755)).unwrap();

        assert_eq!(bundled_greetd_path(&dir), Some(bin.clone()));
        assert!(has_greetd_binary(&dir));

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn greeter_dm_notice_uses_greetlerp_service_when_bundled_or_system_unit_present() {
        let dir = std::env::temp_dir().join(format!("lerp-up-dm-notice-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        let missing_sys_unit = dir.join("missing-greetlerp.service");

        // Host greetd fallback when neither bundled greetd nor system greetlerp.service exists.
        assert_eq!(
            greeter_systemd_unit_at(&dir, &missing_sys_unit),
            "greetd.service"
        );
        let host_notice = format_greeter_dm_notice("sddm", "greetd.service").unwrap();
        assert!(host_notice.contains(
            "sudo systemctl disable sddm.service && sudo systemctl enable greetd.service"
        ));
        assert!(host_notice.contains("reboot"));
        assert_eq!(format_greeter_dm_notice("greetd", "greetd.service"), None);

        // System greetlerp.service present -> greetlerp.service.
        let present_sys_unit = dir.join("greetlerp.service");
        fs::write(&present_sys_unit, "[Unit]\n").unwrap();
        assert_eq!(
            greeter_systemd_unit_at(&dir, &present_sys_unit),
            "greetlerp.service"
        );

        // Bundled /opt/lerp/current/bin/greetd present -> greetlerp.service even without system unit.
        let bin = dir.join("current/bin/greetd");
        fs::create_dir_all(bin.parent().unwrap()).unwrap();
        fs::write(&bin, "#!/bin/sh\nexit 0\n").unwrap();
        fs::set_permissions(&bin, fs::Permissions::from_mode(0o755)).unwrap();
        assert_eq!(
            greeter_systemd_unit_at(&dir, &missing_sys_unit),
            "greetlerp.service"
        );

        let bundled_notice = format_greeter_dm_notice("gdm", "greetlerp.service").unwrap();
        assert!(bundled_notice.contains("greetlerp was installed but NOT enabled."));
        assert!(bundled_notice.contains(
            "sudo systemctl disable gdm.service && sudo systemctl enable greetlerp.service"
        ));

        // Existing greetd.service conflicts with bundled greetlerp.service, so notice is still printed.
        let conflict_notice =
            format_greeter_dm_notice("greetd.service", "greetlerp.service").unwrap();
        assert!(conflict_notice.contains(
            "sudo systemctl disable greetd.service && sudo systemctl enable greetlerp.service"
        ));

        // Already running greetlerp -> no notice.
        assert_eq!(
            format_greeter_dm_notice("greetlerp", "greetlerp.service"),
            None
        );

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn uninstall_bundled_greeter_disables_greetlerp_sets_env_and_reloads() {
        let dir =
            std::env::temp_dir().join(format!("lerp-up-greeter-uninst-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        let log = dir.join("calls.log");
        let stub_systemctl = dir.join("systemctl");
        let greeter_script =
            dir.join("releases/1.0.0/desktop/share/lerp/greeter/scripts/install.sh");
        fs::create_dir_all(greeter_script.parent().unwrap()).unwrap();

        fs::write(
            &stub_systemctl,
            format!(
                "#!/bin/sh\nprintf 'systemctl %s\\n' \"$*\" >> '{}'\n",
                log.display()
            ),
        )
        .unwrap();
        fs::set_permissions(&stub_systemctl, fs::Permissions::from_mode(0o755)).unwrap();

        fs::write(
            &greeter_script,
            format!(
                "#!/bin/sh\nprintf 'install.sh %s bundled=%s\\n' \"$*\" \"${{LERP_UNINSTALL_BUNDLED:-}}\" >> '{}'\n",
                log.display()
            ),
        )
        .unwrap();
        fs::set_permissions(&greeter_script, fs::Permissions::from_mode(0o755)).unwrap();

        let etc_unit = dir.join("etc/systemd/system/greetlerp.service");
        let greeter_fonts_dir = dir.join("usr/local/share/fonts/lerp-greeter");
        fs::create_dir_all(&greeter_fonts_dir).unwrap();
        fs::write(greeter_fonts_dir.join("InterVariable.ttf"), b"font-v1").unwrap();

        uninstall_bundled_greeter_inner(
            &dir,
            "1.0.0",
            None,
            true,
            true,
            &etc_unit,
            &stub_systemctl.to_string_lossy(),
            &greeter_fonts_dir,
            false,
            &PrivilegeElevator::Root,
        );

        assert!(!greeter_fonts_dir.exists());

        let lines: Vec<String> = fs::read_to_string(&log)
            .unwrap()
            .lines()
            .map(str::to_string)
            .collect();
        assert_eq!(
            lines,
            vec![
                "systemctl disable greetlerp.service".to_string(),
                "install.sh --uninstall bundled=1".to_string(),
                "systemctl daemon-reload".to_string(),
            ]
        );

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn greeter_install_args_pass_greeter_bin_and_no_enable() {
        let dir = std::env::temp_dir().join(format!("lerp-up-greeter-args-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        let greeter_bin = dir.join("current/bin/lerp-greeter");
        fs::create_dir_all(greeter_bin.parent().unwrap()).unwrap();
        fs::write(&greeter_bin, "#!/bin/sh\nexit 0\n").unwrap();
        fs::set_permissions(&greeter_bin, fs::Permissions::from_mode(0o755)).unwrap();

        let args = build_greeter_install_args(&dir, false);
        assert_eq!(
            args,
            vec![
                OsString::from("--greeter-bin"),
                greeter_bin.clone().into_os_string(),
            ]
        );

        let args_no_enable = build_greeter_install_args(&dir, true);
        assert_eq!(
            args_no_enable,
            vec![
                OsString::from("--greeter-bin"),
                greeter_bin.clone().into_os_string(),
                OsString::from("--no-enable"),
            ]
        );

        fs::remove_file(&greeter_bin).unwrap();
        assert!(build_greeter_install_args(&dir, false).is_empty());
        assert_eq!(
            build_greeter_install_args(&dir, true),
            vec![OsString::from("--no-enable")]
        );

        // SELinux restorecon list includes <sys_bin_dir>/lerp-greeter and greeter fonts dir.
        let restorecon = greeter_restorecon_paths(
            Path::new("/usr/local/bin"),
            Path::new(DEFAULT_GREETER_FONTS_DIR),
        );
        assert!(restorecon.contains(&PathBuf::from("/usr/local/bin/lerp-greeter")));
        assert!(restorecon.contains(&PathBuf::from("/usr/local/bin/lerp-greeter-session")));
        assert!(restorecon.contains(&PathBuf::from(DEFAULT_GREETER_FONTS_DIR)));

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn sync_greeter_fonts_mirrors_inter_updates_and_cleans_up() {
        let dir =
            std::env::temp_dir().join(format!("lerp-up-greeter-fonts-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        let data_home = dir.join("data");
        let target_dir = dir.join("usr/local/share/fonts/lerp-greeter");

        // No Inter fonts present -> no-op without creating target dir.
        assert!(
            !sync_greeter_fonts(&data_home, &target_dir, false, &PrivilegeElevator::Root).unwrap()
        );
        assert!(!target_dir.exists());

        // Populate $data_home/fonts/inter/ with InterVariable*.ttf and a non-font file.
        let inter_dir = data_home.join("fonts/inter");
        fs::create_dir_all(&inter_dir).unwrap();
        fs::write(inter_dir.join("InterVariable.ttf"), b"inter-var-v1").unwrap();
        fs::write(
            inter_dir.join("InterVariable-Italic.ttf"),
            b"inter-italic-v1",
        )
        .unwrap();
        fs::write(inter_dir.join("OFL.txt"), b"license").unwrap();

        assert!(
            sync_greeter_fonts(&data_home, &target_dir, false, &PrivilegeElevator::Root).unwrap()
        );
        assert_eq!(
            fs::metadata(&target_dir).unwrap().permissions().mode() & 0o777,
            0o755
        );
        assert_eq!(
            fs::read(target_dir.join("InterVariable.ttf")).unwrap(),
            b"inter-var-v1"
        );
        assert_eq!(
            fs::metadata(target_dir.join("InterVariable.ttf"))
                .unwrap()
                .permissions()
                .mode()
                & 0o777,
            0o644
        );
        assert_eq!(
            fs::read(target_dir.join("InterVariable-Italic.ttf")).unwrap(),
            b"inter-italic-v1"
        );
        assert!(!target_dir.join("OFL.txt").exists());

        // Update refreshes modified font and prunes stale font files.
        fs::write(target_dir.join("OldInter.ttf"), b"stale").unwrap();
        fs::write(inter_dir.join("InterVariable.ttf"), b"inter-var-v2").unwrap();
        assert!(
            sync_greeter_fonts(&data_home, &target_dir, false, &PrivilegeElevator::Root).unwrap()
        );
        assert_eq!(
            fs::read(target_dir.join("InterVariable.ttf")).unwrap(),
            b"inter-var-v2"
        );
        assert!(!target_dir.join("OldInter.ttf").exists());

        // Uninstall cleans up target directory completely.
        remove_greeter_fonts(&target_dir, false, &PrivilegeElevator::Root);
        assert!(!target_dir.exists());

        // Fallback to $data_home/fonts/lerp-inter/ (symlinked by deploy_assets_layer).
        fs::remove_dir_all(&inter_dir).unwrap();
        let assets_inter = dir.join("assets/share/fonts/inter");
        fs::create_dir_all(&assets_inter).unwrap();
        fs::write(assets_inter.join("InterVariable.ttf"), b"assets-inter").unwrap();
        std::os::unix::fs::symlink(&assets_inter, data_home.join("fonts/lerp-inter")).unwrap();

        assert!(
            sync_greeter_fonts(&data_home, &target_dir, false, &PrivilegeElevator::Root).unwrap()
        );
        assert_eq!(
            fs::read(target_dir.join("InterVariable.ttf")).unwrap(),
            b"assets-inter"
        );

        remove_greeter_fonts(&target_dir, false, &PrivilegeElevator::Root);
        assert!(!target_dir.exists());

        let _ = fs::remove_dir_all(&dir);
    }
}
