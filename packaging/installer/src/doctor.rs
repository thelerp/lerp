use crate::distro::{
    find_cmd_in_path, is_executable, portal_exists, portal_search_dirs, probe_system,
};
use crate::ledger::{xdg_config_home, xdg_data_home, InstallLedger};
use crate::packages::{PackagesCatalog, Tier};
use crate::session::{gsr_needs_cap_sys_admin, GSR_KMS_SERVER_PATH};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CheckStatus {
    Pass,
    Warn,
    Fail,
}

impl CheckStatus {
    fn label(self) -> &'static str {
        match self {
            CheckStatus::Pass => "PASS",
            CheckStatus::Warn => "WARN",
            CheckStatus::Fail => "FAIL",
        }
    }
}

#[derive(Debug, Clone)]
pub struct DoctorCheck {
    pub name: String,
    pub status: CheckStatus,
    pub detail: String,
}

#[derive(Debug, Clone)]
pub struct DoctorReport {
    pub prefix: PathBuf,
    pub checks: Vec<DoctorCheck>,
}

impl DoctorReport {
    pub fn passed(&self) -> bool {
        !self.checks.iter().any(|c| c.status == CheckStatus::Fail)
    }

    pub fn print(&self) {
        println!("Lerp Doctor (prefix: {})\n", self.prefix.display());
        for c in &self.checks {
            println!("  [{}] {}: {}", c.status.label(), c.name, c.detail);
        }
        println!();
        if self.passed() {
            println!("Doctor result: HEALTHY");
        } else {
            let fails = self
                .checks
                .iter()
                .filter(|c| c.status == CheckStatus::Fail)
                .count();
            println!("Doctor result: {fails} critical issue(s) found");
        }
    }
}

pub fn run_doctor(explicit_prefix: Option<PathBuf>) -> Result<DoctorReport, String> {
    let ledger = InstallLedger::default_path()
        .ok()
        .and_then(|p| InstallLedger::load(&p).ok());
    let prefix = explicit_prefix
        .or_else(|| ledger.as_ref().map(|l| l.prefix.clone()))
        .unwrap_or_else(|| PathBuf::from("/opt/lerp"));
    let user_only = ledger.as_ref().is_some_and(|l| l.user_only);
    let greeter_installed = ledger.as_ref().is_some_and(|l| l.greeter_installed);

    let mut checks = Vec::new();

    // 1. Active <prefix>/current runtime exists
    let current = prefix.join("current");
    let runtime_dir = if current.join("bin").is_dir() {
        Some(current.clone())
    } else if current.join("runtime").join("bin").is_dir() {
        Some(current.join("runtime"))
    } else {
        None
    };

    if let Some(ref rt) = runtime_dir {
        let target = fs::read_link(&current)
            .map(|t| t.display().to_string())
            .unwrap_or_else(|_| rt.display().to_string());
        checks.push(DoctorCheck {
            name: "Active runtime".to_string(),
            status: CheckStatus::Pass,
            detail: format!("{} -> {}", current.display(), target),
        });
    } else {
        checks.push(DoctorCheck {
            name: "Active runtime".to_string(),
            status: CheckStatus::Fail,
            detail: format!(
                "{} does not point to a valid runtime (missing bin/)",
                current.display()
            ),
        });
    }

    // 2. abi-shims initialized
    if let Some(ref rt) = runtime_dir {
        let shims_dir = rt.join("abi-shims");
        if shims_dir.is_dir() {
            let entries: Vec<String> = fs::read_dir(&shims_dir)
                .ok()
                .into_iter()
                .flatten()
                .filter_map(|e| e.ok())
                .map(|e| e.file_name().to_string_lossy().into_owned())
                .collect();
            let detail = if entries.is_empty() {
                format!(
                    "{} initialized (using newer host libstdc++/libgcc_s)",
                    shims_dir.display()
                )
            } else {
                format!(
                    "{} active shims: {}",
                    shims_dir.display(),
                    entries.join(", ")
                )
            };
            checks.push(DoctorCheck {
                name: "ABI shims".to_string(),
                status: CheckStatus::Pass,
                detail,
            });
        } else {
            checks.push(DoctorCheck {
                name: "ABI shims".to_string(),
                status: CheckStatus::Fail,
                detail: format!(
                    "{} directory missing (run {}/bin/lerp-init-abi-shims)",
                    shims_dir.display(),
                    rt.display()
                ),
            });
        }
    } else {
        checks.push(DoctorCheck {
            name: "ABI shims".to_string(),
            status: CheckStatus::Fail,
            detail: "cannot check abi-shims because active runtime is missing".to_string(),
        });
    }

    // 3. ldd zero "not found" on core runtime binaries (with LD_LIBRARY_PATH unset)
    if let Some(ref rt) = runtime_dir {
        checks.push(check_runtime_ldd(rt));
    } else {
        checks.push(DoctorCheck {
            name: "Runtime ldd audit".to_string(),
            status: CheckStatus::Fail,
            detail: "skipped (active runtime missing)".to_string(),
        });
    }

    // 4. All Tier-A host capabilities satisfied
    let catalog = PackagesCatalog::load_embedded()?;
    let probe = probe_system(&catalog)?;
    let missing_required: Vec<String> = probe
        .capabilities
        .iter()
        .filter(|c| c.tier == Tier::Required && !c.satisfied)
        .map(|c| c.id.clone())
        .collect();
    if missing_required.is_empty() {
        checks.push(DoctorCheck {
            name: "Tier-A host capabilities".to_string(),
            status: CheckStatus::Pass,
            detail: "all required host capabilities satisfied".to_string(),
        });
    } else {
        checks.push(DoctorCheck {
            name: "Tier-A host capabilities".to_string(),
            status: CheckStatus::Fail,
            detail: format!(
                "missing required capabilities: {}",
                missing_required.join(", ")
            ),
        });
    }

    let distro_spec = probe.distro_key.as_deref().and_then(|k| catalog.distro(k));
    let portal_dirs = portal_search_dirs(distro_spec);
    let required_portals = ["xdg-desktop-portal", "xdg-desktop-portal-gtk"];
    let missing_portals: Vec<&str> = required_portals
        .iter()
        .copied()
        .filter(|p| !portal_exists(p, &portal_dirs))
        .collect();
    if missing_portals.is_empty() {
        checks.push(DoctorCheck {
            name: "XDG Desktop Portals".to_string(),
            status: CheckStatus::Pass,
            detail: "xdg-desktop-portal and xdg-desktop-portal-gtk found".to_string(),
        });
    } else {
        let searched: Vec<String> = portal_dirs
            .iter()
            .map(|d| d.display().to_string())
            .collect();
        checks.push(DoctorCheck {
            name: "XDG Desktop Portals".to_string(),
            status: CheckStatus::Fail,
            detail: format!(
                "missing portal binary in {}: {}",
                searched.join("|"),
                missing_portals.join(", ")
            ),
        });
    }

    // 6. /etc/pam.d/lerp-lock present and readable (unless user_only)
    checks.push(check_pam_config(
        Path::new("/etc/pam.d/lerp-lock"),
        user_only,
    ));

    // 7. Wayland session entry valid (unless user_only)
    if user_only {
        checks.push(DoctorCheck {
            name: "Wayland session entry".to_string(),
            status: CheckStatus::Pass,
            detail: "skipped (--user-only install)".to_string(),
        });
    } else {
        checks.push(check_wayland_session(Path::new(
            "/usr/share/wayland-sessions/lerp.desktop",
        )));
    }

    // 8. User portal wiring (D-Bus + systemd user service)
    if let (Ok(config_home), Ok(data_home)) = (xdg_config_home(), xdg_data_home()) {
        checks.push(check_user_portal_wiring(&config_home, &data_home));
    } else {
        checks.push(DoctorCheck {
            name: "User portal wiring".to_string(),
            status: CheckStatus::Warn,
            detail: "could not resolve XDG_CONFIG_HOME / XDG_DATA_HOME".to_string(),
        });
    }

    // 9. NVIDIA nvidia_drm.modeset=1 check (only when NVIDIA driver/device is present)
    if let Some(nv_check) = check_nvidia_modeset(
        Path::new("/sys/module/nvidia_drm"),
        Path::new("/dev/nvidia0"),
    ) {
        checks.push(nv_check);
    }

    // 10. Font resolution check (when fc-match is present)
    if let Some(font_check) = check_font_resolution() {
        checks.push(font_check);
    }

    // 11. Greeter health check (when greeter was installed)
    if greeter_installed && !user_only {
        checks.push(check_greeter_health(
            &prefix,
            Path::new("/usr/share/lerp-greeter"),
            Path::new("/usr/local/bin"),
            Path::new("/etc/greetd/config.toml"),
        ));
    }

    // 12. Optional gpu-screen-recorder capability hygiene (only when gsr-kms-server is installed)
    let gsr_path = Path::new(GSR_KMS_SERVER_PATH);
    if gsr_path.is_file() {
        if gsr_needs_cap_sys_admin(gsr_path) {
            checks.push(DoctorCheck {
                name: "gpu-screen-recorder".to_string(),
                status: CheckStatus::Warn,
                detail: format!(
                    "{} lacks cap_sys_admin+ep (Lerp falls back to wf-recorder; fix with: sudo setcap cap_sys_admin+ep {})",
                    gsr_path.display(),
                    gsr_path.display()
                ),
            });
        } else {
            checks.push(DoctorCheck {
                name: "gpu-screen-recorder".to_string(),
                status: CheckStatus::Pass,
                detail: format!("{} has cap_sys_admin+ep", gsr_path.display()),
            });
        }
    }

    Ok(DoctorReport { prefix, checks })
}

pub fn parse_ldd_errors(output: &str) -> Vec<String> {
    output
        .lines()
        .map(str::trim)
        .filter(|l| l.contains("not found") || l.contains("undefined symbol"))
        .map(str::to_string)
        .collect()
}

pub fn collect_runtime_ldd_targets(rt: &Path) -> Vec<(String, PathBuf)> {
    let candidates = [
        "bin/Hyprland",
        "bin/start-hyprland",
        "bin/hyprctl",
        "bin/qs",
        "bin/quickshell",
        "bin/lerp-dev",
        "bin/lerp-settingsd",
        "bin/lerp-sync-toolkits",
        "bin/lerp-config-ctl",
        "bin/lerp-icon-cache",
        "bin/lerp-shell",
        "bin/lerp-shell-ctl",
        "bin/lerp-portal",
        "bin/lerp-dialog-fallback",
        "bin/lerp-greeter",
        "bin/lerp-lock",
        "bin/lerpkit-pool",
        "bin/lerpkit-worker",
        "bin/lerpkit-launch",
        "bin/lerp-thumb-worker",
        "bin/awww",
        "bin/cliphist",
        "libexec/xdg-desktop-portal-hyprland",
        "lib/liblerpkit.so.1",
        "lib/liblerpkit-qt-shim.so.1",
        "lib/liblerp-settings-core.so",
        "lib/liblerp-files-core.so",
        "lib/liblerp-system-core.so",
        "lib/liblerp-system-bridges.so",
        "qml/Lerp/Settings/libsettingscoreplugin.so",
    ];

    let mut targets: Vec<(String, PathBuf)> = candidates
        .iter()
        .map(|rel| ((*rel).to_string(), rt.join(rel)))
        .filter(|(_, p)| p.exists())
        .collect();

    let plugin_dir = rt.join("lib/lerpkit");
    if let Ok(entries) = fs::read_dir(&plugin_dir) {
        let mut plugins: Vec<(String, PathBuf)> = entries
            .filter_map(|e| e.ok())
            .filter_map(|e| {
                let name = e.file_name().to_string_lossy().into_owned();
                let path = e.path();
                if name.starts_with("liblerpkit-") && name.ends_with(".so") && path.is_file() {
                    Some((format!("lib/lerpkit/{name}"), path))
                } else {
                    None
                }
            })
            .collect();
        plugins.sort_by(|a, b| a.0.cmp(&b.0));
        targets.extend(plugins);
    }

    targets
}

fn check_runtime_ldd(rt: &Path) -> DoctorCheck {
    let targets = collect_runtime_ldd_targets(rt);
    let mut checked = 0usize;
    let mut broken = Vec::new();

    for (rel, bin) in targets {
        checked += 1;
        match Command::new("ldd")
            .arg("-r")
            .arg(&bin)
            .env_remove("LD_LIBRARY_PATH")
            .output()
        {
            Ok(out) => {
                let text = format!(
                    "{}\n{}",
                    String::from_utf8_lossy(&out.stdout),
                    String::from_utf8_lossy(&out.stderr)
                );
                let errors = parse_ldd_errors(&text);
                if !errors.is_empty() {
                    broken.push(format!("{rel}: {}", errors.join("; ")));
                }
            }
            Err(e) => {
                return DoctorCheck {
                    name: "Runtime ldd audit".to_string(),
                    status: CheckStatus::Warn,
                    detail: format!("failed to run ldd -r on {rel}: {e}"),
                };
            }
        }
    }

    if checked == 0 {
        DoctorCheck {
            name: "Runtime ldd audit".to_string(),
            status: CheckStatus::Fail,
            detail: format!("no core runtime binaries found under {}", rt.display()),
        }
    } else if !broken.is_empty() {
        DoctorCheck {
            name: "Runtime ldd audit".to_string(),
            status: CheckStatus::Fail,
            detail: format!(
                "unresolved shared libs / undefined symbols: {}",
                broken.join(" | ")
            ),
        }
    } else {
        DoctorCheck {
            name: "Runtime ldd audit".to_string(),
            status: CheckStatus::Pass,
            detail: format!(
                "{checked} runtime binaries/plugins verified with 0 missing libraries or undefined symbols"
            ),
        }
    }
}

pub fn check_greeter_health(
    prefix: &Path,
    greeter_share: &Path,
    sys_bin_dir: &Path,
    greetd_cfg: &Path,
) -> DoctorCheck {
    let mut missing = Vec::new();

    let hypr_cfg = greeter_share.join("hyprland.lua");
    if !hypr_cfg.is_file() {
        missing.push(hypr_cfg.display().to_string());
    }
    let session_bin = sys_bin_dir.join("lerp-greeter-session");
    if !is_executable(&session_bin) {
        missing.push(session_bin.display().to_string());
    }
    let run_bin = sys_bin_dir.join("lerp-greeter-run");
    if !is_executable(&run_bin) {
        missing.push(run_bin.display().to_string());
    }
    if !greetd_cfg.is_file() {
        missing.push(greetd_cfg.display().to_string());
    }

    if !is_executable(&prefix.join("current/bin/lerp-greeter"))
        && !is_executable(&sys_bin_dir.join("lerp-greeter"))
    {
        missing.push(format!(
            "{} (or {})",
            prefix.join("current/bin/lerp-greeter").display(),
            sys_bin_dir.join("lerp-greeter").display()
        ));
    }

    if missing.is_empty() {
        DoctorCheck {
            name: "Greeter health".to_string(),
            status: CheckStatus::Pass,
            detail: "lerp-greeter, session scripts, and greetd config present".to_string(),
        }
    } else {
        DoctorCheck {
            name: "Greeter health".to_string(),
            status: CheckStatus::Fail,
            detail: format!("missing greeter component(s): {}", missing.join(", ")),
        }
    }
}

pub fn check_wayland_session(desktop_path: &Path) -> DoctorCheck {
    let Ok(content) = fs::read_to_string(desktop_path) else {
        return DoctorCheck {
            name: "Wayland session entry".to_string(),
            status: CheckStatus::Fail,
            detail: format!("{} is missing", desktop_path.display()),
        };
    };

    let exec_line = content
        .lines()
        .map(str::trim)
        .find_map(|l| l.strip_prefix("Exec="));

    let Some(exec_val) = exec_line else {
        return DoctorCheck {
            name: "Wayland session entry".to_string(),
            status: CheckStatus::Fail,
            detail: format!("{} has no Exec= entry", desktop_path.display()),
        };
    };

    let exec_bin = exec_val.split_whitespace().next().unwrap_or("");
    let exec_path = Path::new(exec_bin);
    if exec_path.is_absolute() && is_executable(exec_path) {
        DoctorCheck {
            name: "Wayland session entry".to_string(),
            status: CheckStatus::Pass,
            detail: format!("{} -> {} (executable)", desktop_path.display(), exec_bin),
        }
    } else {
        DoctorCheck {
            name: "Wayland session entry".to_string(),
            status: CheckStatus::Fail,
            detail: format!(
                "{} Exec={} does not exist or is not executable",
                desktop_path.display(),
                exec_bin
            ),
        }
    }
}

pub fn check_pam_config(pam_path: &Path, user_only: bool) -> DoctorCheck {
    let name = format!("PAM config ({})", pam_path.display());
    if user_only {
        return DoctorCheck {
            name,
            status: CheckStatus::Pass,
            detail: "skipped (--user-only install)".to_string(),
        };
    }
    if !pam_path.is_file() {
        return DoctorCheck {
            name,
            status: CheckStatus::Fail,
            detail: format!("{} is missing", pam_path.display()),
        };
    }
    match fs::File::open(pam_path) {
        Ok(_) => DoctorCheck {
            name,
            status: CheckStatus::Pass,
            detail: "present and readable".to_string(),
        },
        Err(e) => DoctorCheck {
            name,
            status: CheckStatus::Fail,
            detail: format!("{} exists but is not readable: {e}", pam_path.display()),
        },
    }
}

pub fn check_user_portal_wiring(config_home: &Path, data_home: &Path) -> DoctorCheck {
    let dbus_service =
        data_home.join("dbus-1/services/org.freedesktop.impl.portal.desktop.hyprland.service");
    let systemd_unit = config_home.join("systemd/user/xdg-desktop-portal-hyprland.service");

    let mut missing = Vec::new();
    if !dbus_service.is_file() {
        missing.push(dbus_service.display().to_string());
    }
    if !systemd_unit.is_file() {
        missing.push(systemd_unit.display().to_string());
    }

    if missing.is_empty() {
        DoctorCheck {
            name: "User portal wiring".to_string(),
            status: CheckStatus::Pass,
            detail: "D-Bus service and systemd user unit present".to_string(),
        }
    } else {
        DoctorCheck {
            name: "User portal wiring".to_string(),
            status: CheckStatus::Warn,
            detail: format!("missing user portal file(s): {}", missing.join(", ")),
        }
    }
}

pub fn check_nvidia_modeset(
    sys_module_nvidia_drm: &Path,
    dev_nvidia0: &Path,
) -> Option<DoctorCheck> {
    if !sys_module_nvidia_drm.exists() && !dev_nvidia0.exists() {
        return None;
    }
    let modeset_path = sys_module_nvidia_drm.join("parameters/modeset");
    match fs::read_to_string(&modeset_path) {
        Ok(raw) => {
            let val = raw.trim();
            if val == "Y" || val == "y" || val == "1" {
                Some(DoctorCheck {
                    name: "NVIDIA DRM modeset".to_string(),
                    status: CheckStatus::Pass,
                    detail: format!("nvidia_drm.modeset={val} (enabled)"),
                })
            } else {
                Some(DoctorCheck {
                    name: "NVIDIA DRM modeset".to_string(),
                    status: CheckStatus::Warn,
                    detail: format!(
                        "{} is '{val}' (expected Y or 1); set nvidia_drm.modeset=1 for Wayland",
                        modeset_path.display()
                    ),
                })
            }
        }
        Err(e) => Some(DoctorCheck {
            name: "NVIDIA DRM modeset".to_string(),
            status: CheckStatus::Warn,
            detail: format!(
                "NVIDIA device detected but failed to read {}: {e}; ensure nvidia_drm.modeset=1",
                modeset_path.display()
            ),
        }),
    }
}

fn check_font_resolution() -> Option<DoctorCheck> {
    find_cmd_in_path("fc-match")?;

    let mut resolved = Vec::new();
    let mut warnings = Vec::new();
    for (alias, expected_substr) in [
        ("sans-serif", "inter"),
        ("monospace", "jetbrains"),
        ("emoji", "emoji"),
    ] {
        match Command::new("fc-match")
            .args(["-f", "%{family}", alias])
            .output()
        {
            Ok(out) if out.status.success() => {
                let family = String::from_utf8_lossy(&out.stdout).trim().to_string();
                if family.is_empty() {
                    warnings.push(format!("{alias}=<empty>"));
                } else {
                    if !family.to_lowercase().contains(expected_substr) {
                        warnings.push(format!("{alias}->{family}"));
                    }
                    resolved.push(format!("{alias}={family}"));
                }
            }
            Ok(out) => warnings.push(format!("{alias} (exit {})", out.status)),
            Err(e) => warnings.push(format!("{alias} ({e})")),
        }
    }

    if warnings.is_empty() {
        Some(DoctorCheck {
            name: "Font resolution".to_string(),
            status: CheckStatus::Pass,
            detail: resolved.join(", "),
        })
    } else {
        let detail = if resolved.is_empty() {
            warnings.join(", ")
        } else {
            format!(
                "{} (fallback/missing: {})",
                resolved.join(", "),
                warnings.join(", ")
            )
        };
        Some(DoctorCheck {
            name: "Font resolution".to_string(),
            status: CheckStatus::Warn,
            detail,
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::os::unix::fs::PermissionsExt;

    #[test]
    fn wayland_session_validation() {
        let dir = std::env::temp_dir().join(format!("lerp-up-doc-test-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();

        let session_bin = dir.join("hyprlerp-session");
        fs::write(&session_bin, "#!/bin/sh\nexit 0\n").unwrap();
        let mut perms = fs::metadata(&session_bin).unwrap().permissions();
        perms.set_mode(0o755);
        fs::set_permissions(&session_bin, perms).unwrap();

        let desktop = dir.join("lerp.desktop");
        fs::write(
            &desktop,
            format!(
                "[Desktop Entry]\nName=Lerp\nExec={}\nType=Application\n",
                session_bin.display()
            ),
        )
        .unwrap();

        let ok = check_wayland_session(&desktop);
        assert_eq!(ok.status, CheckStatus::Pass);

        fs::remove_file(&session_bin).unwrap();
        let bad = check_wayland_session(&desktop);
        assert_eq!(bad.status, CheckStatus::Fail);

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn nvidia_modeset_and_user_portal_and_pam_checks() {
        let dir = std::env::temp_dir().join(format!("lerp-up-doc-ext-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();

        // No NVIDIA hardware -> None
        assert!(check_nvidia_modeset(&dir.join("nvidia_drm"), &dir.join("nvidia0")).is_none());

        // NVIDIA present with modeset=N -> Warn
        let mod_dir = dir.join("nvidia_drm");
        fs::create_dir_all(mod_dir.join("parameters")).unwrap();
        fs::write(mod_dir.join("parameters/modeset"), "N\n").unwrap();
        let warn = check_nvidia_modeset(&mod_dir, &dir.join("nvidia0")).unwrap();
        assert_eq!(warn.status, CheckStatus::Warn);

        // NVIDIA present with modeset=Y -> Pass
        fs::write(mod_dir.join("parameters/modeset"), "Y\n").unwrap();
        let pass = check_nvidia_modeset(&mod_dir, &dir.join("nvidia0")).unwrap();
        assert_eq!(pass.status, CheckStatus::Pass);

        // User portal wiring missing -> Warn; present -> Pass
        let cfg = dir.join("config");
        let data = dir.join("data");
        assert_eq!(
            check_user_portal_wiring(&cfg, &data).status,
            CheckStatus::Warn
        );
        fs::create_dir_all(data.join("dbus-1/services")).unwrap();
        fs::write(
            data.join("dbus-1/services/org.freedesktop.impl.portal.desktop.hyprland.service"),
            "[D-BUS Service]\n",
        )
        .unwrap();
        fs::create_dir_all(cfg.join("systemd/user")).unwrap();
        fs::write(
            cfg.join("systemd/user/xdg-desktop-portal-hyprland.service"),
            "[Service]\n",
        )
        .unwrap();
        assert_eq!(
            check_user_portal_wiring(&cfg, &data).status,
            CheckStatus::Pass
        );

        // PAM check
        let pam = dir.join("lerp-lock");
        assert_eq!(check_pam_config(&pam, false).status, CheckStatus::Fail);
        assert_eq!(check_pam_config(&pam, true).status, CheckStatus::Pass);
        fs::write(&pam, "auth include system-auth\n").unwrap();
        assert_eq!(check_pam_config(&pam, false).status, CheckStatus::Pass);

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn parse_ldd_errors_detects_not_found_and_undefined_symbol() {
        let clean = "\tlinux-vdso.so.1 (0x00007fff)\n\tliblerpkit.so.1 => /opt/lerp/current/lib/liblerpkit.so.1 (0x00007f00)\n";
        assert!(parse_ldd_errors(clean).is_empty());

        let broken = "\
\tliblerpkit.so.1 => /opt/lerp/current/lib/liblerpkit.so.1 (0x00007f00)
\tlibmissing.so.2 => not found
undefined symbol: _ZN4lerp3kit12MissingClassC1Ev\t(/opt/lerp/current/lib/lerpkit/liblerpkit-files.so)
";
        let errs = parse_ldd_errors(broken);
        assert_eq!(errs.len(), 2);
        assert!(errs[0].contains("libmissing.so.2 => not found"));
        assert!(errs[1].contains("undefined symbol: _ZN4lerp3kit12MissingClassC1Ev"));
    }

    #[test]
    fn collect_runtime_ldd_targets_discovers_lerpkit_binaries_libs_and_plugins() {
        let dir = std::env::temp_dir().join(format!("lerp-up-ldd-targets-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(dir.join("bin")).unwrap();
        fs::create_dir_all(dir.join("lib/lerpkit")).unwrap();

        for rel in [
            "bin/lerp-shell",
            "bin/lerp-settingsd",
            "bin/lerp-dialog-fallback",
            "bin/lerp-greeter",
            "bin/lerp-lock",
            "bin/lerpkit-pool",
            "bin/lerpkit-worker",
            "lib/liblerpkit.so.1",
            "lib/lerpkit/liblerpkit-calc.so",
            "lib/lerpkit/liblerpkit-files.so",
            "lib/lerpkit/liblerpkit-settings.so",
            "lib/lerpkit/unrelated.txt",
        ] {
            fs::write(dir.join(rel), b"stub").unwrap();
        }

        let targets: Vec<String> = collect_runtime_ldd_targets(&dir)
            .into_iter()
            .map(|(rel, _)| rel)
            .collect();
        for expected in [
            "bin/lerp-shell",
            "bin/lerp-settingsd",
            "bin/lerp-dialog-fallback",
            "bin/lerp-greeter",
            "bin/lerp-lock",
            "bin/lerpkit-pool",
            "bin/lerpkit-worker",
            "lib/liblerpkit.so.1",
            "lib/lerpkit/liblerpkit-calc.so",
            "lib/lerpkit/liblerpkit-files.so",
            "lib/lerpkit/liblerpkit-settings.so",
        ] {
            assert!(
                targets.iter().any(|t| t == expected),
                "missing expected ldd target {expected} in {targets:?}"
            );
        }
        assert!(
            !targets.iter().any(|t| t.contains("unrelated.txt")),
            "non-plugin file should not be collected: {targets:?}"
        );
        assert!(
            !targets.iter().any(|t| t == "bin/qs"),
            "absent legacy binary must be skipped: {targets:?}"
        );

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn greeter_health_requires_lerp_greeter_binary() {
        let dir = std::env::temp_dir().join(format!("lerp-up-greeter-doc-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        let prefix = dir.join("opt/lerp");
        let share = dir.join("usr/share/lerp-greeter");
        let sys_bin = dir.join("usr/local/bin");
        let greetd_cfg = dir.join("etc/greetd/config.toml");

        fs::create_dir_all(prefix.join("current/bin")).unwrap();
        fs::create_dir_all(&share).unwrap();
        fs::create_dir_all(&sys_bin).unwrap();
        fs::create_dir_all(greetd_cfg.parent().unwrap()).unwrap();

        fs::write(share.join("hyprland.lua"), "-- greeter hyprland\n").unwrap();
        fs::write(&greetd_cfg, "[default_session]\n").unwrap();
        for b in [
            prefix.join("current/bin/lerp-greeter"),
            sys_bin.join("lerp-greeter-session"),
            sys_bin.join("lerp-greeter-run"),
        ] {
            fs::write(&b, "#!/bin/sh\nexit 0\n").unwrap();
            fs::set_permissions(&b, fs::Permissions::from_mode(0o755)).unwrap();
        }

        let ok = check_greeter_health(&prefix, &share, &sys_bin, &greetd_cfg);
        assert_eq!(ok.status, CheckStatus::Pass, "detail: {}", ok.detail);
        assert!(ok.detail.contains("lerp-greeter"));

        fs::remove_file(prefix.join("current/bin/lerp-greeter")).unwrap();
        let bad = check_greeter_health(&prefix, &share, &sys_bin, &greetd_cfg);
        assert_eq!(bad.status, CheckStatus::Fail, "detail: {}", bad.detail);

        let _ = fs::remove_dir_all(&dir);
    }
}
