use crate::archive::{
    http_download_file, http_get_bytes, sanitize_download_filename, validate_http_url,
    validate_sha256_hex, verify_sha256,
};
use crate::distro::{
    find_cmd_in_path, is_valid_version_id, validated_version_id, PrivilegeElevator, ProbeReport,
};
use crate::fs_ops::{
    atomic_write_file, install_elevated_file, is_regular_non_symlink_file, run_elevated_cmd,
    PrivateTempDir,
};
use crate::ledger::sha256_file;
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

#[derive(Debug, Clone, PartialEq, Eq)]
pub(crate) struct GhosttyReleaseAsset {
    pub(crate) name: String,
    pub(crate) url: String,
    pub(crate) sha256: Option<String>,
    pub(crate) checksum_url: Option<String>,
    pub(crate) checksum_is_single_file: bool,
}

pub(crate) fn validate_ghostty_deb_url(url: &str) -> Result<(), String> {
    validate_http_url(url, false)?;
    let rest = url
        .strip_prefix("https://")
        .ok_or_else(|| format!("refusing non-HTTPS Ghostty URL: {url}"))?;
    let host = rest.split('/').next().unwrap_or("");
    if host.contains('@') {
        return Err(format!("refusing Ghostty URL with userinfo: {url}"));
    }
    let trusted = url.starts_with("https://github.com/mkasberg/ghostty-ubuntu/releases/download/")
        || url.starts_with("https://objects.githubusercontent.com/");
    if !trusted {
        return Err(format!(
            "refusing untrusted Ghostty download host/path: {url}"
        ));
    }
    Ok(())
}

pub(crate) fn parse_github_asset_sha256(asset: &serde_json::Value) -> Result<Option<String>, String> {
    let Some(raw) = asset.get("digest").and_then(|v| v.as_str()) else {
        return Ok(None);
    };
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return Ok(None);
    }
    let hex_part = trimmed
        .strip_prefix("sha256:")
        .ok_or_else(|| format!("unsupported GitHub asset digest format: {raw:?}"))?;
    Ok(Some(validate_sha256_hex(hex_part)?))
}

pub(crate) fn parse_sha256_manifest_for_file(
    text: &str,
    filename: &str,
    single_file: bool,
) -> Option<String> {
    if single_file {
        let token = text.split_whitespace().next()?;
        return validate_sha256_hex(token).ok();
    }
    for line in text.lines() {
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') {
            continue;
        }
        let mut parts = trimmed.split_whitespace();
        let Some(digest) = parts.next() else {
            continue;
        };
        let Some(file_col) = parts.next() else {
            continue;
        };
        let clean_name = file_col.trim_start_matches('*');
        let base_name = clean_name.rsplit('/').next().unwrap_or(clean_name);
        if clean_name == filename || base_name == filename {
            if let Ok(valid) = validate_sha256_hex(digest) {
                return Some(valid);
            }
        }
    }
    None
}

pub(crate) fn find_ghostty_release_asset(
    releases: &serde_json::Value,
    suffix: &str,
) -> Result<GhosttyReleaseAsset, String> {
    let arr = releases
        .as_array()
        .ok_or_else(|| "ghostty-ubuntu releases JSON is not an array".to_string())?;
    for rel in arr {
        let Some(assets) = rel.get("assets").and_then(|v| v.as_array()) else {
            continue;
        };
        for asset in assets {
            let name = asset.get("name").and_then(|v| v.as_str()).unwrap_or("");
            let url = asset
                .get("browser_download_url")
                .and_then(|v| v.as_str())
                .unwrap_or("");
            if !name.ends_with(suffix) || url.is_empty() {
                continue;
            }
            validate_ghostty_deb_url(url)?;
            let safe_name = sanitize_download_filename(name, "ghostty.deb")?;
            let sha256 = parse_github_asset_sha256(asset)?;
            let mut checksum_url = None;
            let mut checksum_is_single_file = false;
            if sha256.is_none() {
                let sidecar_name = format!("{safe_name}.sha256");
                for cand in assets {
                    let cname = cand.get("name").and_then(|v| v.as_str()).unwrap_or("");
                    let curl = cand
                        .get("browser_download_url")
                        .and_then(|v| v.as_str())
                        .unwrap_or("");
                    if curl.is_empty() || validate_ghostty_deb_url(curl).is_err() {
                        continue;
                    }
                    if cname == sidecar_name {
                        checksum_url = Some(curl.to_string());
                        checksum_is_single_file = true;
                        break;
                    }
                    let upper = cname.to_ascii_uppercase();
                    if checksum_url.is_none()
                        && (upper == "SHA256SUMS"
                            || upper == "SHA256SUMS.TXT"
                            || upper == "CHECKSUMS.TXT"
                            || upper.ends_with(".SHA256SUMS"))
                    {
                        checksum_url = Some(curl.to_string());
                        checksum_is_single_file = false;
                    }
                }
            }
            return Ok(GhosttyReleaseAsset {
                name: safe_name,
                url: url.to_string(),
                sha256,
                checksum_url,
                checksum_is_single_file,
            });
        }
    }
    Err(format!(
        "no matching Ghostty .deb ending in '{suffix}' found in mkasberg/ghostty-ubuntu"
    ))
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

    let asset = find_ghostty_release_asset(&releases, &suffix)?;
    let expected_sha = match asset.sha256 {
        Some(sha) => sha,
        None => {
            if let Some(ref csum_url) = asset.checksum_url {
                let csum_bytes = http_get_bytes(csum_url)?;
                let csum_text = String::from_utf8_lossy(&csum_bytes);
                parse_sha256_manifest_for_file(
                    &csum_text,
                    &asset.name,
                    asset.checksum_is_single_file,
                )
                .ok_or_else(|| {
                    format!(
                        "Ghostty release checksum asset did not contain a valid SHA-256 for '{}'; refusing to install unverified .deb as root (install ghostty manually or from your distro repository)",
                        asset.name
                    )
                })?
            } else {
                return Err(format!(
                    "Ghostty release asset '{}' has no SHA-256 digest from GitHub API or release checksums; refusing to install unverified .deb as root (install ghostty manually or from your distro repository)",
                    asset.name
                ));
            }
        }
    };

    let stage_dir = PrivateTempDir::new("lerp-ghostty")?;
    let tmp_deb = stage_dir.path().join(&asset.name);
    let cached_deb = download_dir.join(&asset.name);

    // Reuse a cached .deb only if it is a regular non-symlink file matching the verified digest.
    let mut staged_from_cache = false;
    if is_regular_non_symlink_file(&cached_deb).unwrap_or(false)
        && sha256_file(&cached_deb).ok().as_deref() == Some(expected_sha.as_str())
    {
        let (_, mut stage_file) = stage_dir.create_file(&asset.name, 0o600)?;
        let bytes = fs::read(&cached_deb)
            .map_err(|e| format!("failed to read {}: {e}", cached_deb.display()))?;
        stage_file
            .write_all(&bytes)
            .and_then(|()| stage_file.sync_all())
            .map_err(|e| format!("failed to stage {}: {e}", tmp_deb.display()))?;
        drop(stage_file);
        if verify_sha256(&tmp_deb, Some(&expected_sha)).is_ok() {
            staged_from_cache = true;
        } else {
            let _ = fs::remove_file(&tmp_deb);
        }
    }

    if !staged_from_cache {
        println!("Downloading {} from mkasberg/ghostty-ubuntu...", asset.name);
        http_download_file(&asset.url, &tmp_deb, false)?;
        verify_sha256(&tmp_deb, Some(&expected_sha))?;
        // Best-effort cache of verified bytes for future runs.
        if let Ok(bytes) = fs::read(&tmp_deb) {
            let _ = atomic_write_file(&cached_deb, &bytes, Some(0o644));
        }
    }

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
