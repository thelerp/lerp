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

    if distro_key == "fedora" && missing_packages.iter().any(|p| p == "ghostty") {
        enable_fedora_ghostty_copr(probe)?;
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

    if !pkgs_for_pm.is_empty() {
        install_host_packages(distro_spec, &pkgs_for_pm, &probe.privilege_elevator)?;
        installed_packages.extend(pkgs_for_pm);
    }
    if defer_apt_ghostty {
        install_apt_ghostty(probe, download_dir)?;
        installed_packages.push("ghostty".to_string());
    }

    Ok(installed_packages)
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
        let (_, base_args) = spec
            .install_cmd
            .split_first()
            .ok_or_else(|| "install_cmd in packages.toml is empty".to_string())?;
        let mut args: Vec<String> = vec![
            "DEBIAN_FRONTEND=noninteractive".to_string(),
            "apt-get".to_string(),
        ];
        args.extend(base_args.iter().cloned());
        args.extend(packages.iter().cloned());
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

fn ghostty_deb_suffix(probe: &ProbeReport) -> Option<String> {
    let arch = if cfg!(target_arch = "aarch64") {
        "arm64"
    } else {
        "amd64"
    };
    let os_raw = fs::read_to_string("/etc/os-release").unwrap_or_default();
    let get_key = |k: &str| -> Option<String> {
        os_raw.lines().find_map(|line| {
            let val = line.strip_prefix(&format!("{k}="))?;
            Some(val.trim().trim_matches('"').trim_matches('\'').to_string())
        })
    };

    if probe.distro_key.as_deref() == Some("debian") {
        let codename = get_key("VERSION_CODENAME").or_else(|| {
            match probe.os_release.version_id.as_deref() {
                Some("13") => Some("trixie".to_string()),
                Some("14") => Some("forky".to_string()),
                _ => None,
            }
        })?;
        if !is_valid_version_id(&codename) {
            return None;
        }
        return Some(format!("{arch}_{codename}.deb"));
    }

    let ver = get_key("UBUNTU_VERSION_ID").or_else(|| probe.os_release.version_id.clone())?;
    if !is_valid_version_id(&ver) {
        return None;
    }
    Some(format!("{arch}_{ver}.deb"))
}

fn install_apt_ghostty(probe: &ProbeReport, download_dir: &Path) -> Result<(), String> {
    // Ubuntu 26.04+ includes ghostty directly in official repositories.
    let in_apt = Command::new("apt-cache")
        .args(["show", "ghostty"])
        .output()
        .is_ok_and(|o| o.status.success() && !o.stdout.is_empty());
    if in_apt {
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
        http_get_bytes("https://api.github.com/repos/mkasberg/ghostty-ubuntu/releases?per_page=10")?;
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
