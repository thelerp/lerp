use super::host_pkgs::install_host_packages;
use crate::distro::{find_cmd_in_path, PrivilegeElevator};
use crate::packages::DistroSpec;
use std::path::Path;
use std::process::Command;

pub(super) fn has_greetd_binary() -> bool {
    find_cmd_in_path("greetd").is_some()
        || Path::new("/usr/sbin/greetd").is_file()
        || Path::new("/sbin/greetd").is_file()
}

pub(super) fn install_bundled_greeter(
    script_path: &Path,
    theme_dir: &Path,
    distro_spec: &DistroSpec,
    skip_packages: bool,
    elevator: &PrivilegeElevator,
    installed_packages: &mut Vec<String>,
) -> Result<(), String> {
    if !has_greetd_binary() && !skip_packages {
        let pkg = vec!["greetd".to_string()];
        install_host_packages(distro_spec, &pkg, elevator)?;
        installed_packages.push("greetd".to_string());
    }

    let mut cmd = Command::new("bash");
    cmd.arg(script_path);
    if theme_dir.join("shell.qml").is_file() {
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
    if !is_root && sync_bin.is_file() {
        let _ = Command::new(sync_bin).status();
    }
    Ok(())
}

pub(super) fn uninstall_bundled_greeter(prefix: &Path, version: &str) {
    let greeter_script = prefix
        .join("releases")
        .join(version)
        .join("desktop/share/lerp/greeter/scripts/install.sh");
    if greeter_script.is_file() {
        let status = Command::new("bash")
            .arg(&greeter_script)
            .arg("--uninstall")
            .status();
        if let Err(e) = status {
            eprintln!("Warning: failed running greeter uninstall ({e})");
        }
    }
}
