use super::host_pkgs::install_host_packages;
use crate::distro::{
    detect_selinux, find_cmd_in_path, is_executable, PrivilegeElevator, SelinuxMode,
};
use crate::fs_ops::{is_regular_non_symlink_file, run_elevated_cmd};
use crate::ledger::validate_version;
use crate::packages::DistroSpec;
use crate::session::run_restorecon_paths;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

const SYSTEM_GREETLERP_UNIT: &str = "/usr/lib/systemd/system/greetlerp.service";
const ETC_GREETLERP_UNIT: &str = "/etc/systemd/system/greetlerp.service";

pub(super) fn bundled_greetd_path(prefix: &Path) -> Option<PathBuf> {
    let cand = prefix.join("current/bin/greetd");
    if is_executable(&cand) {
        Some(cand)
    } else {
        None
    }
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
    theme_dir: &Path,
    icons_src: Option<&Path>,
    no_enable: bool,
) -> Result<(), String> {
    let mut cmd = Command::new("bash");
    cmd.arg(script_path)
        .env("LERP_RUNTIME_PREFIX", prefix.join("current"));
    if let Some(src) = icons_src {
        cmd.env("LERP_GREETER_ICONS_SRC", src);
    }
    if is_regular_non_symlink_file(&theme_dir.join("shell.qml")).unwrap_or(false) {
        cmd.arg("--theme").arg(theme_dir);
    }
    if no_enable {
        cmd.arg("--no-enable");
    }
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

#[allow(clippy::too_many_arguments)]
pub(super) fn install_bundled_greeter(
    prefix: &Path,
    sys_bin_dir: &Path,
    script_path: &Path,
    theme_dir: &Path,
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
    if !has_greetd_binary(prefix) && !skip_packages {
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
        prefix,
        script_path,
        theme_dir,
        icons_opt.as_deref(),
        !Path::new("/run/systemd/system").is_dir(),
    )?;
    run_greeter_sync_if_non_root(sys_bin_dir, elevator);
    Ok(())
}

pub(super) fn update_bundled_greeter(
    prefix: &Path,
    sys_bin_dir: &Path,
    version: &str,
    elevator: &PrivilegeElevator,
) {
    if let Err(e) = validate_version(version) {
        eprintln!("Warning: skipping greeter update due to invalid version ({e})");
        return;
    }
    let release_desktop = prefix.join("releases").join(version).join("desktop");
    let greeter_script = release_desktop.join("share/lerp/greeter/scripts/install.sh");
    let greeter_theme = release_desktop.join("config/quickshell/LerpGreeter");
    let icons_src = prefix
        .join("releases")
        .join(version)
        .join("assets/share/icons/MacOS-Like-Dark");
    let icons_opt = icons_src.is_dir().then_some(icons_src.as_path());
    match is_regular_non_symlink_file(&greeter_script) {
        Ok(true) => {
            if let Err(e) =
                run_greeter_install_script(prefix, &greeter_script, &greeter_theme, icons_opt, true)
            {
                eprintln!("Warning: failed updating greeter assets ({e})");
                return;
            }
            if matches!(
                detect_selinux(),
                SelinuxMode::Enforcing | SelinuxMode::Permissive
            ) {
                run_restorecon_paths(
                    &[
                        PathBuf::from("/usr/share/lerp-greeter"),
                        PathBuf::from("/etc/greetd"),
                        PathBuf::from("/var/lib/lerp-greeter"),
                        PathBuf::from("/var/cache/lerp-greeter"),
                        sys_bin_dir.join("lerp-greeter-session"),
                        sys_bin_dir.join("lerp-greeter-run"),
                        sys_bin_dir.join("lerp-greeter-sync"),
                    ],
                    elevator,
                );
            }
            run_greeter_sync_if_non_root(sys_bin_dir, elevator);
        }
        Ok(false) => {}
        Err(e) => eprintln!("Warning: skipping greeter update ({e})"),
    }
}

pub(super) fn uninstall_bundled_greeter(
    prefix: &Path,
    version: &str,
    run_systemctl: bool,
    had_bundled_greetd: bool,
    elevator: &PrivilegeElevator,
) {
    uninstall_bundled_greeter_inner(
        prefix,
        version,
        run_systemctl && Path::new("/run/systemd/system").is_dir(),
        had_bundled_greetd,
        Path::new(ETC_GREETLERP_UNIT),
        "systemctl",
        elevator,
    );
}

pub(super) fn uninstall_bundled_greeter_inner(
    prefix: &Path,
    version: &str,
    has_systemd_runtime: bool,
    had_bundled_greetd: bool,
    etc_greetlerp_unit: &Path,
    systemctl_bin: &str,
    elevator: &PrivilegeElevator,
) {
    if let Err(e) = validate_version(version) {
        eprintln!("Warning: skipping greeter uninstall due to invalid version ({e})");
        return;
    }
    let greeter_script = prefix
        .join("releases")
        .join(version)
        .join("desktop/share/lerp/greeter/scripts/install.sh");

    if has_systemd_runtime && (had_bundled_greetd || etc_greetlerp_unit.exists()) {
        // Disable before install.sh deletes /etc/systemd/system/greetlerp.service so display-manager.service symlink is cleaned up.
        let _ = run_elevated_cmd(elevator, systemctl_bin, &["disable", "greetlerp.service"]);
    }

    match is_regular_non_symlink_file(&greeter_script) {
        Ok(true) => {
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
        Ok(false) => {}
        Err(e) => eprintln!("Warning: skipping greeter uninstall ({e})"),
    }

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
        uninstall_bundled_greeter_inner(
            &dir,
            "1.0.0",
            true,
            true,
            &etc_unit,
            &stub_systemctl.to_string_lossy(),
            &PrivilegeElevator::Root,
        );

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
}
