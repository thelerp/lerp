use super::host_pkgs::install_host_packages;
use crate::distro::{find_cmd_in_path, is_executable, PrivilegeElevator};
use crate::fs_ops::is_regular_non_symlink_file;
use crate::ledger::validate_version;
use crate::packages::DistroSpec;
use std::path::{Path, PathBuf};
use std::process::Command;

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

pub(super) fn install_bundled_greeter(
    prefix: &Path,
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

    let mut cmd = Command::new("bash");
    cmd.arg(script_path)
        .env("LERP_RUNTIME_PREFIX", prefix.join("current"));
    if is_regular_non_symlink_file(&theme_dir.join("shell.qml")).unwrap_or(false) {
        cmd.arg("--theme").arg(theme_dir);
    }
    if !Path::new("/run/systemd/system").is_dir() {
        cmd.arg("--no-enable");
    }
    let status = cmd
        .status()
        .map_err(|e| format!("failed to launch greeter installer {}: {e}", script_path.display()))?;
    if !status.success() {
        return Err(format!(
            "greeter installer failed with status {}",
            status.code().unwrap_or(1)
        ));
    }

    // Mirror the calling user's wallpaper and appearance when running as a regular user.
    let is_root = matches!(elevator, PrivilegeElevator::Root);
    let sync_bin = Path::new("/usr/local/bin/lerp-greeter-sync");
    if !is_root && is_regular_non_symlink_file(sync_bin).unwrap_or(false) {
        let _ = Command::new(sync_bin).status();
    }
    Ok(())
}

pub(super) fn uninstall_bundled_greeter(prefix: &Path, version: &str) {
    if let Err(e) = validate_version(version) {
        eprintln!("Warning: skipping greeter uninstall due to invalid version ({e})");
        return;
    }
    let greeter_script = prefix
        .join("releases")
        .join(version)
        .join("desktop/share/lerp/greeter/scripts/install.sh");
    match is_regular_non_symlink_file(&greeter_script) {
        Ok(true) => {
            let status = Command::new("bash")
                .arg(&greeter_script)
                .arg("--uninstall")
                .status();
            if let Err(e) = status {
                eprintln!("Warning: failed running greeter uninstall ({e})");
            }
        }
        Ok(false) => {}
        Err(e) => eprintln!("Warning: skipping greeter uninstall ({e})"),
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
}
