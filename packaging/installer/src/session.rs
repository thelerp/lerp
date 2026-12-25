use crate::distro::{find_cmd_in_path, is_executable, PrivilegeElevator};
use crate::fs_ops::{atomic_symlink, atomic_write_file, install_elevated_file, run_elevated_cmd};
use crate::ledger::{ConfigMode, InstalledFile};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

pub const GSR_KMS_SERVER_PATH: &str = "/usr/bin/gsr-kms-server";

pub const HYPRLAND_PORTALS_CONF: &str =
    include_str!("../../templates/portals/hyprland-portals.conf");
const LERP_PORTAL_FILE: &str = include_str!("../../templates/portals/lerp.portal");
const LERP_SESSION_TARGET: &str = include_str!("../../templates/portals/lerp-session.target");
const XDPH_DBUS_SERVICE_IN: &str =
    include_str!("../../templates/portals/org.freedesktop.impl.portal.desktop.hyprland.service.in");
const XDPH_SYSTEMD_SERVICE_IN: &str =
    include_str!("../../templates/portals/xdg-desktop-portal-hyprland.service.in");
const LERP_PORTAL_SYSTEMD_SERVICE_IN: &str =
    include_str!("../../templates/portals/lerp-portal-globalshortcuts.service.in");
const LERP_PORTAL_DBUS_SERVICE_IN: &str =
    include_str!("../../templates/portals/org.freedesktop.impl.portal.desktop.lerp.service.in");
const LERP_PORTAL_DROPIN_IN: &str = include_str!("../../templates/portals/lerp-portal.conf.in");
const LERP_SETTINGSD_SERVICE_IN: &str =
    include_str!("../../templates/portals/lerp-settingsd.service.in");
const LERP_SETTINGS_DBUS_SERVICE_IN: &str =
    include_str!("../../templates/portals/org.lerp.Settings.service.in");
const LERP_DESKTOP_IN: &str = include_str!("../../templates/session/lerp.desktop.in");
const LERP_LOCK_PAM_IN: &str = include_str!("../../templates/session/lerp-lock.pam.in");
const HYPRLERP_SESSION_TEMPLATE: &str = include_str!("../../../compositor/hyprlerp-session");

fn find_sbin_cmd(cmd: &str) -> Option<PathBuf> {
    if let Some(found) = find_cmd_in_path(cmd) {
        return Some(found);
    }
    for dir in ["/sbin", "/usr/sbin"] {
        let candidate = Path::new(dir).join(cmd);
        if is_executable(&candidate) {
            return Some(candidate);
        }
    }
    None
}

fn sh_single_quote(value: &str) -> String {
    format!("'{}'", value.replace('\'', "'\\''"))
}

pub fn install_pam_config(
    etc_pam_dir: &Path,
    pam_auth_include: &str,
    elevator: &PrivilegeElevator,
) -> Result<InstalledFile, String> {
    let content = LERP_LOCK_PAM_IN
        .replace("@MANAGER@", "lerp-up")
        .replace("@PAM_INCLUDE@", pam_auth_include);
    install_elevated_file(
        &etc_pam_dir.join("lerp-lock"),
        content.as_bytes(),
        0o644,
        elevator,
    )
}

pub fn render_session_script(prefix: &Path, config_mode: ConfigMode) -> Result<String, String> {
    let prefix_str = prefix
        .to_str()
        .ok_or_else(|| format!("install prefix is not valid UTF-8: {}", prefix.display()))?;
    if prefix_str.is_empty() || prefix_str.bytes().any(|b| b < 0x20 || b == 0x7f) {
        return Err(format!(
            "invalid install prefix for session script: {prefix_str:?}"
        ));
    }
    let default_prefix = sh_single_quote(&format!("{prefix_str}/current"));
    let mode_str = match config_mode {
        ConfigMode::Isolated => "isolated",
        ConfigMode::Merge => "merge",
    };
    let rendered = HYPRLERP_SESSION_TEMPLATE
        .replacen(
            "default_prefix=''",
            &format!("default_prefix={default_prefix}"),
            1,
        )
        .replacen(
            "default_config_mode=''",
            &format!("default_config_mode='{mode_str}'"),
            1,
        );
    if !rendered.contains(&format!("default_prefix={default_prefix}"))
        || !rendered.contains(&format!("default_config_mode='{mode_str}'"))
    {
        return Err("embedded compositor/hyprlerp-session is missing default_prefix/default_config_mode hooks".to_string());
    }
    Ok(rendered)
}

pub fn install_session_script(
    sys_bin_dir: &Path,
    prefix: &Path,
    config_mode: ConfigMode,
    elevator: &PrivilegeElevator,
) -> Result<InstalledFile, String> {
    let script = render_session_script(prefix, config_mode)?;
    install_elevated_file(
        &sys_bin_dir.join("hyprlerp-session"),
        script.as_bytes(),
        0o755,
        elevator,
    )
}

fn resolve_portal_bin_with_bin_home(prefix: &Path, bin_home: &Path) -> PathBuf {
    let cand = bin_home.join("lerp-portal-globalshortcuts");
    if is_executable(&cand) {
        return cand;
    }
    if let Some(found) = find_cmd_in_path("lerp-portal-globalshortcuts") {
        return found;
    }
    let prefix_cand = prefix.join("current/bin/lerp-portal-globalshortcuts");
    if is_executable(&prefix_cand) {
        return prefix_cand;
    }
    for sys_cand in [
        Path::new("/usr/bin/lerp-portal-globalshortcuts"),
        Path::new("/opt/lerp/current/bin/lerp-portal-globalshortcuts"),
    ] {
        if is_executable(sys_cand) {
            return sys_cand.to_path_buf();
        }
    }
    cand
}

pub fn install_user_portal_wiring(
    prefix: &Path,
    config_home: &Path,
    data_home: &Path,
) -> Result<Vec<PathBuf>, String> {
    let bin_home = std::env::var_os("XDG_BIN_HOME")
        .filter(|v| !v.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| {
            crate::ledger::home_dir()
                .unwrap_or_else(|_| PathBuf::from("/usr/local"))
                .join(".local/bin")
        });
    install_user_portal_wiring_for_bin_home(prefix, config_home, data_home, &bin_home)
}

fn install_user_portal_wiring_for_bin_home(
    prefix: &Path,
    config_home: &Path,
    data_home: &Path,
    bin_home: &Path,
) -> Result<Vec<PathBuf>, String> {
    let mut created = Vec::new();
    let xdph_exec = prefix.join("current/libexec/xdg-desktop-portal-hyprland");

    let dbus_service_path =
        data_home.join("dbus-1/services/org.freedesktop.impl.portal.desktop.hyprland.service");
    let xdph_str = xdph_exec.to_string_lossy();
    let dbus_service_content = XDPH_DBUS_SERVICE_IN.replace("@XDPH_EXEC@", &xdph_str);
    atomic_write_file(
        &dbus_service_path,
        dbus_service_content.as_bytes(),
        Some(0o644),
    )?;
    created.push(dbus_service_path);

    let systemd_service_path = config_home.join("systemd/user/xdg-desktop-portal-hyprland.service");
    let systemd_service_content = XDPH_SYSTEMD_SERVICE_IN.replace("@XDPH_EXEC@", &xdph_str);
    atomic_write_file(
        &systemd_service_path,
        systemd_service_content.as_bytes(),
        Some(0o644),
    )?;
    created.push(systemd_service_path);

    let session_target_path = config_home.join("systemd/user/lerp-session.target");
    atomic_write_file(
        &session_target_path,
        LERP_SESSION_TARGET.as_bytes(),
        Some(0o644),
    )?;
    created.push(session_target_path);

    let settingsd_bin = {
        let user_bin = bin_home.join("lerp-settingsd");
        let prefix_bin = prefix.join("current/bin/lerp-settingsd");
        if is_executable(&user_bin) {
            user_bin
        } else if is_executable(&prefix_bin) {
            prefix_bin
        } else {
            PathBuf::from("/usr/bin/lerp-settingsd")
        }
    };
    let settingsd_bin_str = settingsd_bin.to_string_lossy();

    let settingsd_service_path = config_home.join("systemd/user/lerp-settingsd.service");
    let settingsd_service_content =
        LERP_SETTINGSD_SERVICE_IN.replace("@LERP_SETTINGSD_EXEC@", &settingsd_bin_str);
    atomic_write_file(
        &settingsd_service_path,
        settingsd_service_content.as_bytes(),
        Some(0o644),
    )?;
    created.push(settingsd_service_path);

    let settings_dbus_service_path = data_home.join("dbus-1/services/org.lerp.Settings.service");
    let settings_dbus_service_content =
        LERP_SETTINGS_DBUS_SERVICE_IN.replace("@LERP_SETTINGSD_EXEC@", &settingsd_bin_str);
    atomic_write_file(
        &settings_dbus_service_path,
        settings_dbus_service_content.as_bytes(),
        Some(0o644),
    )?;
    created.push(settings_dbus_service_path);

    let portal_src = prefix.join("current/share/xdg-desktop-portal/portals/hyprland.portal");
    if portal_src.is_file() {
        let portal_dest = data_home.join("xdg-desktop-portal/portals/hyprland.portal");
        let bytes = fs::read(&portal_src)
            .map_err(|e| format!("failed to read {}: {e}", portal_src.display()))?;
        atomic_write_file(&portal_dest, &bytes, Some(0o644))?;
        created.push(portal_dest);
    }

    let portals_conf_path = config_home.join("xdg-desktop-portal/hyprland-portals.conf");
    if fs::symlink_metadata(&portals_conf_path).is_err() {
        atomic_write_file(
            &portals_conf_path,
            HYPRLAND_PORTALS_CONF.as_bytes(),
            Some(0o644),
        )?;
        created.push(portals_conf_path.clone());
    }

    let routes_to_lerp = fs::read_to_string(&portals_conf_path)
        .is_ok_and(|content| content.lines().any(|l| l.trim().ends_with("=lerp")));
    if routes_to_lerp {
        let pdir = data_home.join("lerp/portals");
        fs::create_dir_all(&pdir)
            .map_err(|e| format!("failed to create {}: {e}", pdir.display()))?;

        for src_dir in [
            PathBuf::from("/usr/share/xdg-desktop-portal/portals"),
            prefix.join("current/share/xdg-desktop-portal/portals"),
        ] {
            if let Ok(entries) = fs::read_dir(&src_dir) {
                for entry in entries.flatten() {
                    let src = entry.path();
                    if src.is_file() && src.extension().is_some_and(|ext| ext == "portal") {
                        let dest = pdir.join(entry.file_name());
                        atomic_symlink(&src, &dest)?;
                        created.push(dest);
                    }
                }
            }
        }

        let lerp_portal_path = pdir.join("lerp.portal");
        atomic_write_file(&lerp_portal_path, LERP_PORTAL_FILE.as_bytes(), Some(0o644))?;
        created.push(lerp_portal_path);

        let portals_conf_link = pdir.join("hyprland-portals.conf");
        atomic_symlink(&portals_conf_path, &portals_conf_link)?;
        created.push(portals_conf_link);

        let portal_bin = resolve_portal_bin_with_bin_home(prefix, bin_home);
        let portal_bin_str = portal_bin.to_string_lossy();

        let lerp_portal_service_path =
            config_home.join("systemd/user/lerp-portal-globalshortcuts.service");
        let lerp_portal_service_content =
            LERP_PORTAL_SYSTEMD_SERVICE_IN.replace("@PORTAL_BIN@", &portal_bin_str);
        atomic_write_file(
            &lerp_portal_service_path,
            lerp_portal_service_content.as_bytes(),
            Some(0o644),
        )?;
        created.push(lerp_portal_service_path);

        let lerp_dbus_service_path =
            data_home.join("dbus-1/services/org.freedesktop.impl.portal.desktop.lerp.service");
        let lerp_dbus_service_content =
            LERP_PORTAL_DBUS_SERVICE_IN.replace("@PORTAL_BIN@", &portal_bin_str);
        atomic_write_file(
            &lerp_dbus_service_path,
            lerp_dbus_service_content.as_bytes(),
            Some(0o644),
        )?;
        created.push(lerp_dbus_service_path);

        let portal_dropin_path =
            config_home.join("systemd/user/xdg-desktop-portal.service.d/lerp-portal.conf");
        let portal_dropin_content =
            LERP_PORTAL_DROPIN_IN.replace("@PORTAL_DIR@", &pdir.to_string_lossy());
        atomic_write_file(
            &portal_dropin_path,
            portal_dropin_content.as_bytes(),
            Some(0o644),
        )?;
        created.push(portal_dropin_path);
    }

    Ok(created)
}

pub fn install_wayland_desktop_entry(
    sys_sessions_dir: &Path,
    session_exec: &Path,
    elevator: &PrivilegeElevator,
) -> Result<InstalledFile, String> {
    let exec_str = session_exec.to_string_lossy();
    let content = LERP_DESKTOP_IN
        .replace("@COMMENT@", "Lerp desktop session")
        .replace("@EXEC@", &exec_str)
        .replace("@TRY_EXEC_LINE@", &format!("TryExec={exec_str}\n"));
    install_elevated_file(
        &sys_sessions_dir.join("lerp.desktop"),
        content.as_bytes(),
        0o644,
        elevator,
    )
}

pub fn run_restorecon(files: &[InstalledFile], elevator: &PrivilegeElevator) {
    let paths: Vec<PathBuf> = files.iter().map(|f| f.path.clone()).collect();
    run_restorecon_paths(&paths, elevator);
}

pub fn run_restorecon_paths(paths: &[PathBuf], elevator: &PrivilegeElevator) {
    let Some(restorecon) = find_sbin_cmd("restorecon") else {
        return;
    };
    let existing: Vec<String> = paths
        .iter()
        .filter(|p| fs::symlink_metadata(p).is_ok())
        .map(|p| p.to_string_lossy().into_owned())
        .collect();
    if existing.is_empty() {
        return;
    }
    let bin = restorecon.to_string_lossy().into_owned();
    let mut args = vec!["-RF", "--"];
    for s in &existing {
        args.push(s.as_str());
    }
    if let Err(e) = run_elevated_cmd(elevator, &bin, &args) {
        eprintln!("Warning: restorecon failed ({e})");
    }
}

fn eval_cap_clauses(expr: &str) -> bool {
    let bytes = expr.as_bytes();
    let mut i = 0;
    let mut effective = false;
    let mut permitted = false;

    while i < bytes.len() {
        while i < bytes.len() && (bytes[i].is_ascii_whitespace() || bytes[i] == b',') {
            i += 1;
        }
        if i >= bytes.len() {
            break;
        }

        let name_start = i;
        while i < bytes.len()
            && !matches!(bytes[i], b'=' | b'+' | b'-')
            && !bytes[i].is_ascii_whitespace()
        {
            i += 1;
        }
        let names_part = &expr[name_start..i];
        if i >= bytes.len() || bytes[i].is_ascii_whitespace() {
            continue;
        }

        let mut applies_to_sys_admin = false;
        let mut names_empty = true;
        for name in names_part.split(',') {
            let n = name.trim();
            if n.is_empty() {
                continue;
            }
            names_empty = false;
            if n == "cap_sys_admin" || n == "all" {
                applies_to_sys_admin = true;
            }
        }

        while i < bytes.len() && matches!(bytes[i], b'=' | b'+' | b'-') {
            let op = bytes[i];
            i += 1;
            let flags_start = i;
            while i < bytes.len() && bytes[i].is_ascii_alphabetic() {
                i += 1;
            }
            let flags = &expr[flags_start..i];
            if names_empty && op == b'=' && flags.is_empty() {
                // Legacy `getcap` prints `<path> = cap_foo+ep`; skip the standalone separator.
                continue;
            }
            if applies_to_sys_admin || names_empty {
                let has_e = flags.contains('e');
                let has_p = flags.contains('p');
                match op {
                    b'=' => {
                        effective = has_e;
                        permitted = has_p;
                    }
                    b'+' => {
                        if has_e {
                            effective = true;
                        }
                        if has_p {
                            permitted = true;
                        }
                    }
                    b'-' => {
                        if has_e {
                            effective = false;
                        }
                        if has_p {
                            permitted = false;
                        }
                    }
                    _ => {}
                }
            }
        }
    }

    effective && permitted
}

pub fn getcap_has_cap_sys_admin(output: &str) -> bool {
    for raw_line in output.lines() {
        let line = raw_line.trim().to_ascii_lowercase();
        if line.is_empty() {
            continue;
        }
        let mut parts = line.split_whitespace();
        let Some(first) = parts.next() else {
            continue;
        };
        let rest: Vec<&str> = parts.collect();
        let expr = if first.starts_with('/') {
            if rest.is_empty() {
                continue;
            }
            rest.join(" ")
        } else if !rest.is_empty() && !first.contains('=') && !first.contains('+') {
            rest.join(" ")
        } else {
            line
        };
        if eval_cap_clauses(&expr) {
            return true;
        }
    }
    false
}

pub fn gsr_needs_cap_sys_admin(gsr_path: &Path) -> bool {
    if !gsr_path.is_file() {
        return false;
    }
    let Some(getcap) = find_sbin_cmd("getcap") else {
        return true;
    };
    let Ok(out) = Command::new(getcap).arg(gsr_path).output() else {
        return true;
    };
    if !out.status.success() {
        return true;
    }
    !getcap_has_cap_sys_admin(&String::from_utf8_lossy(&out.stdout))
}

pub fn ensure_gsr_kms_cap(gsr_path: &Path, elevator: &PrivilegeElevator) -> Result<bool, String> {
    // setcap rejects "--", so require an absolute path.
    if !gsr_path.is_absolute() {
        return Err(format!(
            "refusing non-absolute path for setcap: {}",
            gsr_path.display()
        ));
    }
    if !gsr_needs_cap_sys_admin(gsr_path) {
        return Ok(false);
    }
    let Some(setcap) = find_sbin_cmd("setcap") else {
        eprintln!(
            "Note: {} lacks cap_sys_admin+ep and `setcap` is unavailable; Lerp will use wf-recorder without root prompts.",
            gsr_path.display()
        );
        return Ok(false);
    };
    let setcap_str = setcap.to_string_lossy();
    let path_str = gsr_path.to_string_lossy();
    run_elevated_cmd(elevator, &setcap_str, &["cap_sys_admin+ep", &path_str])?;
    println!(
        "Configured {} with cap_sys_admin+ep (no root prompt during screen recording).",
        gsr_path.display()
    );
    Ok(true)
}

#[cfg(test)]
mod tests {
    use super::{
        getcap_has_cap_sys_admin, install_user_portal_wiring_for_bin_home, render_session_script,
        HYPRLAND_PORTALS_CONF,
    };
    use crate::ledger::ConfigMode;
    use std::fs;
    use std::os::unix::fs::PermissionsExt;
    use std::path::Path;
    use std::process::Command;

    #[test]
    fn gsr_getcap_capability_parser() {
        assert!(getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_sys_admin=ep\n"
        ));
        assert!(getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server = cap_sys_admin+ep\n"
        ));
        assert!(getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_net_raw,cap_sys_admin=ep\n"
        ));
        assert!(getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_net_raw=p,cap_sys_admin=ep\n"
        ));
        assert!(getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_sys_admin+p+e\n"
        ));
        assert!(getcap_has_cap_sys_admin("/usr/bin/gsr-kms-server all=ep\n"));
        assert!(!getcap_has_cap_sys_admin(""));
        assert!(!getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_sys_admin=p\n"
        ));
        assert!(!getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_net_admin=ep\n"
        ));
        assert!(!getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_sys_admin=p,cap_net_raw=ep\n"
        ));
        assert!(!getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_sys_admin=ep-e\n"
        ));
        assert!(!getcap_has_cap_sys_admin(
            "/usr/bin/gsr-kms-server cap_sys_admin_extra=ep\n"
        ));
        assert!(!getcap_has_cap_sys_admin(
            "/tmp/cap_sys_admin=ep/gsr-kms-server\n"
        ));
    }

    #[test]
    fn render_session_script_escapes_and_validates_prefix() {
        let tricky = Path::new("/opt/lerp $(id) 'quoted'");
        let script = render_session_script(tricky, ConfigMode::Isolated).unwrap();
        assert!(script.contains("default_prefix='/opt/lerp $(id) '\\''quoted'\\''/current'"));
        assert!(script.contains("default_config_mode='isolated'"));
        assert!(script.contains(r#"prefix="${HYPRLERP_PREFIX:-$default_prefix}""#));
        assert!(script.contains("LERP_FORCE_NVIDIA"));
        assert!(script.contains("0x10de"));

        let merge_script =
            render_session_script(Path::new("/opt/lerp"), ConfigMode::Merge).unwrap();
        assert!(merge_script.contains("default_config_mode='merge'"));

        assert!(render_session_script(Path::new("/opt/lerp\nevil"), ConfigMode::Isolated).is_err());
        assert!(render_session_script(Path::new(""), ConfigMode::Merge).is_err());
    }

    #[test]
    fn hyprland_portals_conf_matches_portal_setup_script() {
        let tmp = std::env::temp_dir().join(format!("lerp-portals-parity-{}", std::process::id()));
        let _ = fs::remove_dir_all(&tmp);
        let rs_cfg = tmp.join("rs/config");
        let rs_data = tmp.join("rs/data");
        let sh_cfg = tmp.join("sh/config");
        let sh_data = tmp.join("sh/data");
        let stub_bin = tmp.join("bin");
        fs::create_dir_all(&stub_bin).unwrap();
        let stub_systemctl = stub_bin.join("systemctl");
        fs::write(&stub_systemctl, "#!/bin/sh\nexit 0\n").unwrap();
        fs::set_permissions(&stub_systemctl, fs::Permissions::from_mode(0o755)).unwrap();

        let local_bin = tmp.join("home/.local/bin");
        fs::create_dir_all(&local_bin).unwrap();
        let stub_settingsd = local_bin.join("lerp-settingsd");
        fs::write(&stub_settingsd, "#!/bin/sh\nexit 0\n").unwrap();
        fs::set_permissions(&stub_settingsd, fs::Permissions::from_mode(0o755)).unwrap();

        install_user_portal_wiring_for_bin_home(
            &tmp.join("prefix"),
            &rs_cfg,
            &rs_data,
            &local_bin,
        )
        .unwrap();
        let rs_conf =
            fs::read_to_string(rs_cfg.join("xdg-desktop-portal/hyprland-portals.conf")).unwrap();
        assert_eq!(rs_conf, HYPRLAND_PORTALS_CONF);

        let setup_script =
            Path::new(env!("CARGO_MANIFEST_DIR")).join("../../bin/lerp-portal-setup");
        let path_env = format!(
            "{}:{}",
            stub_bin.display(),
            std::env::var("PATH").unwrap_or_default()
        );
        let status = Command::new("sh")
            .arg(&setup_script)
            .arg("--with-session-target")
            .env("HOME", tmp.join("home"))
            .env("XDG_CONFIG_HOME", &sh_cfg)
            .env("XDG_DATA_HOME", &sh_data)
            .env("PATH", path_env)
            .status()
            .unwrap();
        assert!(status.success(), "lerp-portal-setup failed: {status}");

        let sh_conf =
            fs::read_to_string(sh_cfg.join("xdg-desktop-portal/hyprland-portals.conf")).unwrap();
        assert_eq!(rs_conf, sh_conf);

        for (rs_rel, sh_rel, in_cfg) in [
            (
                "lerp/portals/lerp.portal",
                "lerp/portals/lerp.portal",
                false,
            ),
            (
                "dbus-1/services/org.freedesktop.impl.portal.desktop.lerp.service",
                "dbus-1/services/org.freedesktop.impl.portal.desktop.lerp.service",
                false,
            ),
            (
                "dbus-1/services/org.lerp.Settings.service",
                "dbus-1/services/org.lerp.Settings.service",
                false,
            ),
            (
                "systemd/user/lerp-portal-globalshortcuts.service",
                "systemd/user/lerp-portal-globalshortcuts.service",
                true,
            ),
            (
                "systemd/user/lerp-settingsd.service",
                "systemd/user/lerp-settingsd.service",
                true,
            ),
            (
                "systemd/user/lerp-session.target",
                "systemd/user/lerp-session.target",
                true,
            ),
            (
                "systemd/user/xdg-desktop-portal.service.d/lerp-portal.conf",
                "systemd/user/xdg-desktop-portal.service.d/lerp-portal.conf",
                true,
            ),
        ] {
            let (rs_p, sh_p) = if in_cfg {
                (rs_cfg.join(rs_rel), sh_cfg.join(sh_rel))
            } else {
                (rs_data.join(rs_rel), sh_data.join(sh_rel))
            };
            let rs_text = fs::read_to_string(&rs_p).unwrap().replace(
                rs_data.to_string_lossy().as_ref(),
                sh_data.to_string_lossy().as_ref(),
            );
            assert!(
                !rs_text.contains('@'),
                "unresolved template placeholder in {rs_rel}: {rs_text}"
            );
            assert_eq!(
                rs_text,
                fs::read_to_string(&sh_p).unwrap(),
                "mismatch for {rs_rel}"
            );
        }
        let expected_exec = stub_settingsd.to_string_lossy();
        let rs_unit = fs::read_to_string(rs_cfg.join("systemd/user/lerp-settingsd.service")).unwrap();
        assert!(rs_unit.contains(&format!("ExecStart={expected_exec}\n")));
        let rs_dbus = fs::read_to_string(rs_data.join("dbus-1/services/org.lerp.Settings.service")).unwrap();
        assert!(rs_dbus.contains(&format!("Exec={expected_exec}\n")));

        let _ = fs::remove_dir_all(&tmp);
    }
}
