use crate::archive::{http_get_bytes, sanitize_download_filename, validate_http_url};
use crate::distro::{
    find_cmd_in_path, is_valid_version_id, validated_version_id, PrivilegeElevator, ProbeReport,
};
use crate::fs_ops::{atomic_write_file, install_elevated_file, run_elevated_cmd, PrivateTempDir};
use crate::packages::{DistroSpec, PackagesCatalog, Profile};
use std::collections::HashSet;
use std::fs;
use std::io::Write;
use std::path::Path;
use std::process::Command;

pub fn compute_missing_packages(
    probe: &ProbeReport,
    catalog: &PackagesCatalog,
    distro_key: &str,
    distro_spec: &DistroSpec,
    profile: Profile,
) -> Vec<String> {
    let mut seen = HashSet::new();
    let mut pkgs = Vec::new();
    for cap in &probe.capabilities {
        if cap.tier.included_in(profile) && !cap.satisfied {
            for pkg in &cap.distro_packages {
                if seen.insert(pkg.clone()) && !is_package_installed(distro_spec, pkg) {
                    pkgs.push(pkg.clone());
                }
            }
        }
    }
    for pkg in catalog.gpu_vaapi_packages(distro_key, &probe.gpu_vendors) {
        if seen.insert(pkg.clone()) && !is_package_installed(distro_spec, &pkg) {
            pkgs.push(pkg);
        }
    }
    pkgs
}

pub(super) fn install_missing_packages(
    distro_key: &str,
    distro_spec: &DistroSpec,
    probe: &ProbeReport,
    missing_packages: &[String],
    download_dir: &Path,
) -> Result<Vec<String>, String> {
    let mut installed_packages = Vec::new();
    if missing_packages.is_empty() {
        return Ok(installed_packages);
    }

    let mut defer_apt_ghostty = false;
    let mut pkgs_for_pm: Vec<String> = if matches!(distro_key, "ubuntu" | "debian")
        && missing_packages.iter().any(|p| p == "ghostty")
    {
        defer_apt_ghostty = true;
        missing_packages
            .iter()
            .filter(|p| p.as_str() != "ghostty")
            .cloned()
            .collect()
    } else {
        missing_packages.to_vec()
    };

    if distro_key == "fedora" {
        // Skip Fedora packages whose drop-in equivalents are already installed
        // (tuned-ppd, RPM Fusion ffmpeg/VA-API, curl-minimal).
        pkgs_for_pm.retain(|p| match p.as_str() {
            "power-profiles-daemon" => !rpm_provides_installed("ppd-service"),
            "ffmpeg-free" => find_cmd_in_path("ffmpeg").is_none(),
            "curl" => find_cmd_in_path("curl").is_none(),
            "mesa-va-drivers" => !rpm_provides_installed("mesa-va-drivers-freeworld"),
            "libva-intel-media-driver" => !rpm_provides_installed("intel-media-driver"),
            _ => true,
        });
    }

    if distro_key == "fedora" && pkgs_for_pm.iter().any(|p| p == "ghostty") {
        if let Err(e) = enable_fedora_ghostty_copr(probe) {
            eprintln!(
                "Warning: could not enable Fedora COPR scottames/ghostty ({e}); falling back to gnome-console."
            );
            for p in &mut pkgs_for_pm {
                if p == "ghostty" {
                    *p = "gnome-console".to_string();
                }
            }
        }
    }

    // On openSUSE, libva-nvidia-driver may not exist in default repo-oss unless a non-free/OBS repo is enabled.
    if distro_key == "opensuse"
        && pkgs_for_pm.iter().any(|p| p == "libva-nvidia-driver")
        && !is_zypper_package_available("libva-nvidia-driver")
    {
        eprintln!(
            "Note: libva-nvidia-driver is not available in currently enabled openSUSE repos; skipping (enable the NVIDIA/non-free repo if you need NVIDIA VA-API)."
        );
        pkgs_for_pm.retain(|p| p != "libva-nvidia-driver");
    }

    // Fall back to virtual python3-gobject if Tumbleweed rotates past Python 3.13.
    if distro_key == "opensuse"
        && pkgs_for_pm.iter().any(|p| p == "python313-gobject")
        && !is_zypper_package_available("python313-gobject")
        && is_zypper_package_available("python3-gobject")
    {
        for p in &mut pkgs_for_pm {
            if p == "python313-gobject" {
                *p = "python3-gobject".to_string();
            }
        }
    }

    if !pkgs_for_pm.is_empty() {
        install_host_packages(distro_spec, &pkgs_for_pm, &probe.privilege_elevator)?;
        installed_packages.extend(pkgs_for_pm);
    }
    if defer_apt_ghostty {
        match install_apt_ghostty(probe, download_dir) {
            Ok(()) => installed_packages.push("ghostty".to_string()),
            Err(e) => {
                eprintln!(
                    "Warning: could not install Ghostty ({e}); falling back to gnome-console."
                );
                let fallback = vec!["gnome-console".to_string()];
                if let Err(fe) =
                    install_host_packages(distro_spec, &fallback, &probe.privilege_elevator)
                {
                    eprintln!("Warning: could not install fallback gnome-console ({fe}).");
                } else {
                    installed_packages.push("gnome-console".to_string());
                }
            }
        }
    }

    Ok(installed_packages)
}

fn rpm_provides_installed(capability: &str) -> bool {
    Command::new("rpm")
        .args(["-q", "--whatprovides", capability])
        .output()
        .is_ok_and(|o| o.status.success())
}

fn is_package_installed(spec: &DistroSpec, pkg: &str) -> bool {
    let Some((cmd, args)) = spec.query_cmd.split_first() else {
        return false;
    };
    if find_cmd_in_path(cmd).is_none() {
        return false;
    }
    let Ok(out) = Command::new(cmd).args(args).arg(pkg).output() else {
        return false;
    };
    if out.status.success() {
        if spec.package_manager == "apt" {
            return String::from_utf8_lossy(&out.stdout).contains("install ok installed");
        }
        return true;
    }
    // RPM virtual provides (e.g. mesa-dri-drivers -> mesa-va-drivers, ffmpeg-7/8 -> ffmpeg).
    if cmd == "rpm" {
        return Command::new("rpm")
            .args(["-q", "--whatprovides", pkg])
            .output()
            .is_ok_and(|o| o.status.success());
    }
    false
}

fn is_zypper_package_available(pkg: &str) -> bool {
    if find_cmd_in_path("zypper").is_none() {
        return false;
    }
    Command::new("zypper")
        .args(["--non-interactive", "info", pkg])
        .output()
        .is_ok_and(|o| {
            o.status.success()
                && String::from_utf8_lossy(&o.stdout)
                    .lines()
                    .any(|l| l.starts_with("Name"))
        })
}

fn apt_package_available(pkg: &str) -> bool {
    Command::new("apt-cache")
        .args(["show", pkg])
        .output()
        .is_ok_and(|o| o.status.success() && !o.stdout.is_empty())
}

fn resolve_apt_package_fallbacks(packages: &[String]) -> Vec<String> {
    packages
        .iter()
        .map(|pkg| {
            if let Some(base) = pkg.strip_suffix("t64") {
                if !apt_package_available(pkg) && apt_package_available(base) {
                    return base.to_string();
                }
            }
            pkg.clone()
        })
        .collect()
}

pub(super) fn install_host_packages(
    spec: &DistroSpec,
    packages: &[String],
    elevator: &PrivilegeElevator,
) -> Result<(), String> {
    if spec.package_manager == "apt" {
        run_elevated_cmd(
            elevator,
            "env",
            &["DEBIAN_FRONTEND=noninteractive", "apt-get", "update"],
        )?;
        let resolved_pkgs = resolve_apt_package_fallbacks(packages);
        let (_, base_args) = spec
            .install_cmd
            .split_first()
            .ok_or_else(|| "install_cmd in packages.toml is empty".to_string())?;
        let mut args: Vec<String> = vec![
            "DEBIAN_FRONTEND=noninteractive".to_string(),
            "apt-get".to_string(),
        ];
        args.extend(base_args.iter().cloned());
        args.extend(resolved_pkgs.iter().cloned());
        let arg_refs: Vec<&str> = args.iter().map(String::as_str).collect();
        return run_elevated_cmd(elevator, "env", &arg_refs);
    }

    let (cmd, base_args) = spec
        .install_cmd
        .split_first()
        .ok_or_else(|| "install_cmd in packages.toml is empty".to_string())?;

    let mut args: Vec<String> = base_args.to_vec();
    args.extend(packages.iter().cloned());
    let arg_refs: Vec<&str> = args.iter().map(String::as_str).collect();
    run_elevated_cmd(elevator, cmd, &arg_refs)
}

fn enable_fedora_ghostty_copr(probe: &ProbeReport) -> Result<(), String> {
    let repo_path = Path::new("/etc/yum.repos.d/scottames-ghostty.repo");
    if repo_path.exists() {
        return Ok(());
    }
    let ver = validated_version_id(probe.os_release.version_id.as_deref())?.unwrap_or("rawhide");
    let url = format!(
        "https://copr.fedorainfracloud.org/coprs/scottames/ghostty/repo/fedora-{ver}/scottames-ghostty-fedora-{ver}.repo"
    );
    let bytes = http_get_bytes(&url)?;
    install_elevated_file(repo_path, &bytes, 0o644, &probe.privilege_elevator)?;
    println!("Enabled Fedora COPR scottames/ghostty ({})", repo_path.display());
    Ok(())
}

fn ubuntu_codename_to_version(codename: &str) -> Option<&'static str> {
    match codename.trim().to_ascii_lowercase().as_str() {
        "jammy" => Some("22.04"),
        "noble" => Some("24.04"),
        "oracular" => Some("24.10"),
        "plucky" => Some("25.04"),
        "questing" => Some("25.10"),
        "resolute" => Some("26.04"),
        _ => None,
    }
}

pub(crate) fn ghostty_deb_suffix_from_os_release(
    distro_key: Option<&str>,
    version_id: Option<&str>,
    os_raw: &str,
    arch: &str,
) -> Option<String> {
    let get_key = |k: &str| -> Option<String> {
        os_raw.lines().find_map(|line| {
            let val = line.strip_prefix(&format!("{k}="))?;
            Some(val.trim().trim_matches('"').trim_matches('\'').to_string())
        })
    };

    if distro_key == Some("debian") {
        let codename = get_key("VERSION_CODENAME").or_else(|| match version_id {
            Some("12") => Some("bookworm".to_string()),
            Some("13") => Some("trixie".to_string()),
            Some("14") => Some("forky".to_string()),
            _ => None,
        })?;
        if !is_valid_version_id(&codename) {
            return None;
        }
        return Some(format!("{arch}_{codename}.deb"));
    }

    let ver = get_key("UBUNTU_VERSION_ID")
        .or_else(|| {
            get_key("UBUNTU_CODENAME")
                .and_then(|c| ubuntu_codename_to_version(&c).map(str::to_string))
        })
        .or_else(|| version_id.map(str::to_string))?;
    if !is_valid_version_id(&ver) {
        return None;
    }
    Some(format!("{arch}_{ver}.deb"))
}

fn ghostty_deb_suffix(probe: &ProbeReport) -> Option<String> {
    let arch = if cfg!(target_arch = "aarch64") {
        "arm64"
    } else {
        "amd64"
    };
    let os_raw = fs::read_to_string("/etc/os-release").unwrap_or_default();
    ghostty_deb_suffix_from_os_release(
        probe.distro_key.as_deref(),
        probe.os_release.version_id.as_deref(),
        &os_raw,
        arch,
    )
}

fn install_apt_ghostty(probe: &ProbeReport, download_dir: &Path) -> Result<(), String> {
    // Ubuntu 26.04+ includes ghostty directly in official repositories.
    if apt_package_available("ghostty") {
        return run_elevated_cmd(
            &probe.privilege_elevator,
            "env",
            &[
                "DEBIAN_FRONTEND=noninteractive",
                "apt-get",
                "install",
                "-y",
                "--no-install-recommends",
                "ghostty",
            ],
        );
    }

    let suffix = ghostty_deb_suffix(probe).ok_or_else(|| {
        "cannot determine Debian/Ubuntu version suffix for mkasberg/ghostty-ubuntu .deb".to_string()
    })?;
    let api_bytes =
        http_get_bytes("https://api.github.com/repos/mkasberg/ghostty-ubuntu/releases?per_page=30")?;
    let releases: serde_json::Value = serde_json::from_slice(&api_bytes)
        .map_err(|e| format!("failed to parse ghostty-ubuntu releases JSON: {e}"))?;

    let mut found: Option<(String, String)> = None;
    if let Some(arr) = releases.as_array() {
        'outer: for rel in arr {
            if let Some(assets) = rel.get("assets").and_then(|v| v.as_array()) {
                for asset in assets {
                    let name = asset.get("name").and_then(|v| v.as_str()).unwrap_or("");
                    let url = asset
                        .get("browser_download_url")
                        .and_then(|v| v.as_str())
                        .unwrap_or("");
                    if name.ends_with(&suffix) && !url.is_empty() {
                        found = Some((name.to_string(), url.to_string()));
                        break 'outer;
                    }
                }
            }
        }
    }

    let (deb_name, deb_url) = found.ok_or_else(|| {
        format!("no matching Ghostty .deb ending in '{suffix}' found in mkasberg/ghostty-ubuntu")
    })?;
    validate_http_url(&deb_url, false)?;
    let safe_deb_name = sanitize_download_filename(&deb_name, "ghostty.deb")?;
    fs::create_dir_all(download_dir)
        .map_err(|e| format!("failed to create {}: {e}", download_dir.display()))?;
    let deb_path = download_dir.join(&safe_deb_name);
    if !deb_path.is_file() {
        println!("Downloading {safe_deb_name} from mkasberg/ghostty-ubuntu...");
        let deb_bytes = http_get_bytes(&deb_url)?;
        atomic_write_file(&deb_path, &deb_bytes, Some(0o644))?;
    }
    let stage_dir = PrivateTempDir::new("lerp-ghostty")?;
    let (tmp_deb, mut stage_file) = stage_dir.create_file(&safe_deb_name, 0o600)?;
    let deb_bytes = fs::read(&deb_path)
        .map_err(|e| format!("failed to read {}: {e}", deb_path.display()))?;
    stage_file
        .write_all(&deb_bytes)
        .and_then(|()| stage_file.sync_all())
        .map_err(|e| format!("failed to stage {}: {e}", tmp_deb.display()))?;
    drop(stage_file);
    let deb_str = tmp_deb.to_string_lossy();
    run_elevated_cmd(
        &probe.privilege_elevator,
        "env",
        &[
            "DEBIAN_FRONTEND=noninteractive",
            "apt-get",
            "install",
            "-y",
            "--no-install-recommends",
            "--",
            &deb_str,
        ],
    )
}
