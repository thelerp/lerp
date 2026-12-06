use crate::fs_ops::{atomic_replace_dir, random_hex_suffix, PrivateTempDir};
use crate::ledger::sha256_file;
use ruzstd::decoding::StreamingDecoder;
use serde::Deserialize;
use std::fs::{self, File, OpenOptions};
use std::io::{BufReader, Read, Seek};
use std::os::unix::fs::{OpenOptionsExt, PermissionsExt};
use std::path::{Component, Path, PathBuf};
use std::sync::{Arc, OnceLock};
use std::time::Duration;
use tar::{Archive, EntryType};

pub const MAX_HTTP_BYTES: u64 = 64 * 1024 * 1024;
pub const MAX_DOWNLOAD_BYTES: u64 = 2 * 1024 * 1024 * 1024;

static HTTP_AGENT: OnceLock<ureq::Agent> = OnceLock::new();

#[derive(Debug, Clone, Deserialize)]
pub struct Manifest {
    pub version: Option<String>,
    pub runtime: Option<ManifestArtifact>,
    pub desktop: Option<ManifestArtifact>,
    pub assets: Option<ManifestArtifact>,
}

#[derive(Debug, Clone, Deserialize)]
pub struct ManifestArtifact {
    pub url: String,
    pub sha256: Option<String>,
}

fn http_agent() -> &'static ureq::Agent {
    HTTP_AGENT.get_or_init(|| {
        let _ = rustls_rustcrypto::provider().install_default();
        let provider = Arc::new(rustls_rustcrypto::provider());
        ureq::Agent::config_builder()
            .https_only(true)
            .timeout_connect(Some(Duration::from_secs(15)))
            .timeout_recv_response(Some(Duration::from_secs(30)))
            .timeout_per_read(Some(Duration::from_secs(60)))
            .timeout_global(Some(Duration::from_secs(600)))
            .tls_config(
                ureq::tls::TlsConfig::builder()
                    .provider(ureq::tls::TlsProvider::Rustls)
                    .unversioned_rustls_crypto_provider(provider)
                    .build(),
            )
            .build()
            .new_agent()
    })
}

pub fn validate_http_url(url: &str, allow_insecure_http: bool) -> Result<(), String> {
    if url.is_empty() || url.bytes().any(|b| b <= 0x20 || b == 0x7f) {
        return Err(format!("invalid URL: {url:?}"));
    }
    if let Some(rest) = url.strip_prefix("https://") {
        let host = rest.split('/').next().unwrap_or("");
        if host.is_empty() {
            return Err(format!("URL missing host: {url}"));
        }
        return Ok(());
    }
    if let Some(rest) = url.strip_prefix("http://") {
        if !allow_insecure_http {
            return Err(format!(
                "refusing plaintext HTTP URL {url} (pass --allow-insecure-http to override)"
            ));
        }
        let host = rest.split('/').next().unwrap_or("");
        if host.is_empty() {
            return Err(format!("URL missing host: {url}"));
        }
        return Ok(());
    }
    Err(format!("unsupported URL scheme: {url}"))
}

pub fn validate_sha256_hex(raw: &str) -> Result<String, String> {
    let norm = raw.trim().to_ascii_lowercase();
    if norm.len() != 64 || !norm.bytes().all(|b| b.is_ascii_hexdigit()) {
        return Err(format!(
            "invalid SHA-256 digest (expected 64 hexadecimal characters): {raw:?}"
        ));
    }
    Ok(norm)
}

pub fn sanitize_download_filename(url: &str, fallback: &str) -> Result<String, String> {
    let no_frag = url.split('#').next().unwrap_or(url);
    let no_query = no_frag.split('?').next().unwrap_or(no_frag);
    let candidate = no_query.rsplit('/').next().unwrap_or("");
    let name = if candidate.is_empty() {
        fallback
    } else {
        candidate
    };
    if name.is_empty()
        || name == "."
        || name == ".."
        || name.starts_with('.')
        || name.starts_with('-')
        || name.contains("..")
        || !name
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'.' | b'_' | b'-'))
    {
        return Err(format!(
            "unsafe download filename derived from {url:?}: {name:?}"
        ));
    }
    Ok(name.to_string())
}

pub fn http_get_bytes(url: &str) -> Result<Vec<u8>, String> {
    http_get_bytes_with_policy(url, false)
}

pub fn http_get_bytes_with_policy(url: &str, allow_insecure_http: bool) -> Result<Vec<u8>, String> {
    validate_http_url(url, allow_insecure_http)?;
    let mut resp = http_agent()
        .get(url)
        .config()
        .https_only(!allow_insecure_http)
        .build()
        .header("User-Agent", "lerp-up/0.1")
        .call()
        .map_err(|e| format!("HTTP GET {url} failed: {e}"))?;
    resp.body_mut()
        .with_config()
        .limit(MAX_HTTP_BYTES)
        .read_to_vec()
        .map_err(|e| format!("failed reading HTTP body from {url}: {e}"))
}

pub fn http_download_file(
    url: &str,
    dest: &Path,
    allow_insecure_http: bool,
) -> Result<(), String> {
    http_download_file_with_limit(url, dest, allow_insecure_http, MAX_DOWNLOAD_BYTES)
}

pub fn http_download_file_with_limit(
    url: &str,
    dest: &Path,
    allow_insecure_http: bool,
    max_bytes: u64,
) -> Result<(), String> {
    validate_http_url(url, allow_insecure_http)?;
    let mut resp = http_agent()
        .get(url)
        .config()
        .https_only(!allow_insecure_http)
        .build()
        .header("User-Agent", "lerp-up/0.1")
        .call()
        .map_err(|e| format!("HTTP GET {url} failed: {e}"))?;

    if let Some(len) = resp
        .headers()
        .get("content-length")
        .and_then(|v| v.to_str().ok())
        .and_then(|s| s.trim().parse::<u64>().ok())
    {
        if len > max_bytes {
            return Err(format!(
                "download {url} exceeds size limit ({len} > {max_bytes} bytes)"
            ));
        }
    }

    let parent = dest
        .parent()
        .ok_or_else(|| format!("download path has no parent: {}", dest.display()))?;
    fs::create_dir_all(parent)
        .map_err(|e| format!("failed to create {}: {e}", parent.display()))?;
    let base_name = dest
        .file_name()
        .and_then(|n| n.to_str())
        .unwrap_or("download");
    let tmp = parent.join(format!(".{base_name}.part.{}", random_hex_suffix()));
    let mut out = OpenOptions::new()
        .write(true)
        .create_new(true)
        .mode(0o600)
        .open(&tmp)
        .map_err(|e| format!("failed to create {}: {e}", tmp.display()))?;

    let mut limited = resp.body_mut().as_reader().take(max_bytes.saturating_add(1));
    let copied = match std::io::copy(&mut limited, &mut out) {
        Ok(n) => n,
        Err(e) => {
            drop(out);
            let _ = fs::remove_file(&tmp);
            return Err(format!("failed downloading {url}: {e}"));
        }
    };
    if copied > max_bytes {
        drop(out);
        let _ = fs::remove_file(&tmp);
        return Err(format!(
            "download {url} exceeded size limit of {max_bytes} bytes"
        ));
    }
    if let Err(e) = out.sync_all() {
        drop(out);
        let _ = fs::remove_file(&tmp);
        return Err(format!("failed flushing {}: {e}", tmp.display()));
    }
    drop(out);
    fs::rename(&tmp, dest).map_err(|e| {
        let _ = fs::remove_file(&tmp);
        format!("failed moving {} to {}: {e}", tmp.display(), dest.display())
    })
}

pub fn load_manifest(
    source: &str,
    allow_insecure_http: bool,
) -> Result<(Manifest, Option<PathBuf>), String> {
    if source.starts_with("http://") || source.starts_with("https://") {
        let bytes = http_get_bytes_with_policy(source, allow_insecure_http)?;
        let manifest: Manifest = serde_json::from_slice(&bytes)
            .map_err(|e| format!("failed to parse manifest from {source}: {e}"))?;
        Ok((manifest, None))
    } else {
        let p = Path::new(source);
        let raw = fs::read_to_string(p)
            .map_err(|e| format!("failed to read manifest {}: {e}", p.display()))?;
        let manifest: Manifest = serde_json::from_str(&raw)
            .map_err(|e| format!("failed to parse manifest {}: {e}", p.display()))?;
        Ok((manifest, p.parent().map(Path::to_path_buf)))
    }
}

fn resolve_local_sha(
    path: &Path,
    manifest_art: Option<&ManifestArtifact>,
) -> Result<Option<String>, String> {
    if let Some(sidecar) = read_sha256_sidecar(path)? {
        return Ok(Some(sidecar));
    }
    match manifest_art.and_then(|a| a.sha256.as_deref()) {
        Some(raw) => Ok(Some(validate_sha256_hex(raw)?)),
        None => Ok(None),
    }
}

pub fn resolve_artifact(
    local: Option<&Path>,
    manifest_art: Option<&ManifestArtifact>,
    manifest_base: Option<&Path>,
    download_dir: &Path,
    kind: &str,
    dry_run: bool,
    allow_insecure_http: bool,
) -> Result<Option<(PathBuf, Option<String>)>, String> {
    if let Some(p) = local {
        if !p.is_file() {
            return Err(format!("{kind} tarball not found: {}", p.display()));
        }
        let sha = resolve_local_sha(p, manifest_art)?;
        return Ok(Some((p.to_path_buf(), sha)));
    }

    let Some(art) = manifest_art else {
        return Ok(None);
    };

    if art.url.starts_with("http://") || art.url.starts_with("https://") {
        validate_http_url(&art.url, allow_insecure_http)?;
        let raw_sha = art.sha256.as_deref().ok_or_else(|| {
            format!(
                "remote {kind} artifact {} is missing a required sha256 digest in manifest",
                art.url
            )
        })?;
        let expected_sha = validate_sha256_hex(raw_sha)?;
        let filename = sanitize_download_filename(&art.url, kind)?;
        let dest = download_dir.join(&filename);
        if dest.parent() != Some(download_dir) {
            return Err(format!(
                "resolved download path escapes download directory: {}",
                dest.display()
            ));
        }
        if !dry_run {
            http_download_file(&art.url, &dest, allow_insecure_http)?;
        }
        return Ok(Some((dest, Some(expected_sha))));
    }

    let rel = Path::new(&art.url);
    let resolved = if rel.is_relative() {
        manifest_base.map_or_else(|| rel.to_path_buf(), |b| b.join(rel))
    } else {
        rel.to_path_buf()
    };
    if !resolved.is_file() {
        return Err(format!("{kind} artifact not found: {}", resolved.display()));
    }
    let sha = resolve_local_sha(&resolved, Some(art))?;
    Ok(Some((resolved, sha)))
}

pub fn read_sha256_sidecar(tarball: &Path) -> Result<Option<String>, String> {
    let sidecar_path = PathBuf::from(format!("{}.sha256", tarball.display()));
    if !sidecar_path.is_file() {
        return Ok(None);
    }
    let raw = fs::read_to_string(&sidecar_path)
        .map_err(|e| format!("failed to read {}: {e}", sidecar_path.display()))?;
    let token = raw
        .split_whitespace()
        .next()
        .ok_or_else(|| format!("empty sha256 sidecar: {}", sidecar_path.display()))?;
    Ok(Some(validate_sha256_hex(token)?))
}

pub fn verify_sha256(path: &Path, expected: Option<&str>) -> Result<String, String> {
    let actual = sha256_file(path)?;
    if let Some(exp) = expected {
        let exp_norm = validate_sha256_hex(exp)?;
        if actual != exp_norm {
            return Err(format!(
                "SHA-256 mismatch for {}: expected {exp_norm}, got {actual}",
                path.display()
            ));
        }
    }
    Ok(actual)
}

pub fn unpack_archive_atomic(
    archive: &Path,
    final_dir: &Path,
    post_extract: Option<fn(&Path) -> Result<(), String>>,
) -> Result<(), String> {
    let parent = final_dir
        .parent()
        .ok_or_else(|| format!("target dir has no parent: {}", final_dir.display()))?;
    fs::create_dir_all(parent)
        .map_err(|e| format!("failed to create {}: {e}", parent.display()))?;

    let prefix = format!(
        ".{}.tmp",
        final_dir
            .file_name()
            .and_then(|n| n.to_str())
            .unwrap_or("extract")
    );
    let tmp_dir = PrivateTempDir::new_in(parent, &prefix)?;

    extract_archive(archive, tmp_dir.path())?;
    if let Some(hook) = post_extract {
        hook(tmp_dir.path())?;
    }
    // PrivateTempDir starts at 0700; make the deployed release directory
    // traversable so non-root users and the greeter account can run /opt/lerp.
    fs::set_permissions(tmp_dir.path(), fs::Permissions::from_mode(0o755))
        .map_err(|e| format!("failed to set mode on {}: {e}", tmp_dir.path().display()))?;
    atomic_replace_dir(tmp_dir.path(), final_dir)
}

pub fn extract_archive(archive_path: &Path, dest_dir: &Path) -> Result<(), String> {
    let mut file = File::open(archive_path)
        .map_err(|e| format!("failed to open {}: {e}", archive_path.display()))?;
    let mut magic = [0u8; 4];
    let n = file
        .read(&mut magic)
        .map_err(|e| format!("failed reading {}: {e}", archive_path.display()))?;
    let is_zstd = (n == 4 && magic == [0x28, 0xB5, 0x2F, 0xFD])
        || archive_path.to_string_lossy().ends_with(".zst");
    file.rewind()
        .map_err(|e| format!("failed to rewind {}: {e}", archive_path.display()))?;

    let buf = BufReader::new(file);
    if is_zstd {
        let decoder = StreamingDecoder::new(buf).map_err(|e| {
            format!(
                "failed to initialize zstd decoder for {}: {e}",
                archive_path.display()
            )
        })?;
        unpack_tar_reader(decoder, dest_dir, archive_path)
    } else {
        unpack_tar_reader(buf, dest_dir, archive_path)
    }
}

fn clean_relative_tar_path(raw: &Path, archive_path: &Path) -> Result<PathBuf, String> {
    if raw.is_absolute() {
        return Err(format!(
            "refusing absolute path in {}: {}",
            archive_path.display(),
            raw.display()
        ));
    }
    let mut clean = PathBuf::new();
    for comp in raw.components() {
        match comp {
            Component::CurDir => {}
            Component::Normal(part) => {
                if part.to_string_lossy().contains('\0') {
                    return Err(format!(
                        "refusing NUL byte in path in {}",
                        archive_path.display()
                    ));
                }
                clean.push(part);
            }
            Component::ParentDir | Component::RootDir | Component::Prefix(_) => {
                return Err(format!(
                    "refusing unsafe path traversal in {}: {}",
                    archive_path.display(),
                    raw.display()
                ));
            }
        }
    }
    Ok(clean)
}

fn ensure_no_symlink_ancestors(root: &Path, rel: &Path, archive_path: &Path) -> Result<(), String> {
    let mut cur = root.to_path_buf();
    let Some(parent) = rel.parent() else {
        return Ok(());
    };
    for comp in parent.components() {
        if let Component::Normal(part) = comp {
            cur.push(part);
            if let Ok(meta) = fs::symlink_metadata(&cur) {
                if meta.file_type().is_symlink() {
                    return Err(format!(
                        "refusing to unpack through symlink directory {} in {}",
                        cur.display(),
                        archive_path.display()
                    ));
                }
                if !meta.is_dir() {
                    return Err(format!(
                        "non-directory ancestor {} while unpacking {}",
                        cur.display(),
                        archive_path.display()
                    ));
                }
            }
        }
    }
    Ok(())
}

fn validate_symlink_target(
    rel_link_path: &Path,
    target: &Path,
    archive_path: &Path,
) -> Result<(), String> {
    if target.is_absolute() {
        return Err(format!(
            "refusing absolute symlink target {} -> {} in {}",
            rel_link_path.display(),
            target.display(),
            archive_path.display()
        ));
    }
    let mut stack: Vec<std::ffi::OsString> = Vec::new();
    if let Some(parent) = rel_link_path.parent() {
        for comp in parent.components() {
            if let Component::Normal(part) = comp {
                stack.push(part.to_os_string());
            }
        }
    }
    for comp in target.components() {
        match comp {
            Component::CurDir => {}
            Component::Normal(part) => stack.push(part.to_os_string()),
            Component::ParentDir => {
                if stack.pop().is_none() {
                    return Err(format!(
                        "refusing symlink escaping extraction root: {} -> {} in {}",
                        rel_link_path.display(),
                        target.display(),
                        archive_path.display()
                    ));
                }
            }
            Component::RootDir | Component::Prefix(_) => {
                return Err(format!(
                    "refusing absolute symlink target {} -> {} in {}",
                    rel_link_path.display(),
                    target.display(),
                    archive_path.display()
                ));
            }
        }
    }
    Ok(())
}

fn unpack_tar_reader<R: Read>(
    reader: R,
    dest_dir: &Path,
    archive_path: &Path,
) -> Result<(), String> {
    fs::create_dir_all(dest_dir)
        .map_err(|e| format!("failed to create {}: {e}", dest_dir.display()))?;
    let canonical_root = fs::canonicalize(dest_dir)
        .map_err(|e| format!("failed to canonicalize {}: {e}", dest_dir.display()))?;

    let mut tar = Archive::new(reader);
    let entries = tar
        .entries()
        .map_err(|e| format!("failed reading entries in {}: {e}", archive_path.display()))?;

    for entry_res in entries {
        let mut entry = entry_res
            .map_err(|e| format!("failed reading tar entry in {}: {e}", archive_path.display()))?;
        let entry_type = entry.header().entry_type();
        let raw_path = entry
            .path()
            .map_err(|e| format!("invalid path in {}: {e}", archive_path.display()))?
            .into_owned();
        let rel_path = clean_relative_tar_path(&raw_path, archive_path)?;
        let raw_mode = entry.header().mode().unwrap_or(0o644);
        let safe_mode = raw_mode & 0o0777;

        match entry_type {
            EntryType::Directory => {
                if rel_path.as_os_str().is_empty() {
                    continue;
                }
                ensure_no_symlink_ancestors(dest_dir, &rel_path, archive_path)?;
                let target = dest_dir.join(&rel_path);
                if let Ok(meta) = fs::symlink_metadata(&target) {
                    if meta.file_type().is_symlink() {
                        return Err(format!(
                            "refusing directory entry over symlink {} in {}",
                            rel_path.display(),
                            archive_path.display()
                        ));
                    }
                }
                fs::create_dir_all(&target)
                    .map_err(|e| format!("failed to create dir {}: {e}", target.display()))?;
                let dir_mode = safe_mode | 0o700;
                fs::set_permissions(&target, fs::Permissions::from_mode(dir_mode))
                    .map_err(|e| format!("failed to set mode on {}: {e}", target.display()))?;
            }
            EntryType::Regular | EntryType::Continuous => {
                if rel_path.as_os_str().is_empty() {
                    return Err(format!("empty regular file path in {}", archive_path.display()));
                }
                ensure_no_symlink_ancestors(dest_dir, &rel_path, archive_path)?;
                let target = dest_dir.join(&rel_path);
                if let Some(parent) = target.parent() {
                    fs::create_dir_all(parent)
                        .map_err(|e| format!("failed to create {}: {e}", parent.display()))?;
                }
                if let Ok(meta) = fs::symlink_metadata(&target) {
                    if meta.file_type().is_symlink() {
                        return Err(format!(
                            "refusing file entry overwriting symlink {} in {}",
                            rel_path.display(),
                            archive_path.display()
                        ));
                    }
                    if meta.is_file() {
                        fs::remove_file(&target)
                            .map_err(|e| format!("failed to replace {}: {e}", target.display()))?;
                    }
                }
                let mut out = OpenOptions::new()
                    .write(true)
                    .create_new(true)
                    .mode(safe_mode)
                    .open(&target)
                    .map_err(|e| format!("failed to create {}: {e}", target.display()))?;
                std::io::copy(&mut entry, &mut out)
                    .map_err(|e| format!("failed extracting {}: {e}", rel_path.display()))?;
                drop(out);
                fs::set_permissions(&target, fs::Permissions::from_mode(safe_mode))
                    .map_err(|e| format!("failed to set mode on {}: {e}", target.display()))?;
            }
            EntryType::Symlink => {
                if rel_path.as_os_str().is_empty() {
                    return Err(format!("empty symlink path in {}", archive_path.display()));
                }
                ensure_no_symlink_ancestors(dest_dir, &rel_path, archive_path)?;
                let link_target = entry
                    .link_name()
                    .map_err(|e| format!("invalid symlink target in {}: {e}", archive_path.display()))?
                    .ok_or_else(|| {
                        format!(
                            "symlink entry {} missing target in {}",
                            rel_path.display(),
                            archive_path.display()
                        )
                    })?
                    .into_owned();
                validate_symlink_target(&rel_path, &link_target, archive_path)?;
                let target = dest_dir.join(&rel_path);
                if let Some(parent) = target.parent() {
                    fs::create_dir_all(parent)
                        .map_err(|e| format!("failed to create {}: {e}", parent.display()))?;
                }
                if fs::symlink_metadata(&target).is_ok() {
                    let _ = fs::remove_file(&target);
                }
                std::os::unix::fs::symlink(&link_target, &target).map_err(|e| {
                    format!(
                        "failed to create symlink {} -> {}: {e}",
                        target.display(),
                        link_target.display()
                    )
                })?;
            }
            EntryType::Link => {
                if rel_path.as_os_str().is_empty() {
                    return Err(format!("empty hardlink path in {}", archive_path.display()));
                }
                ensure_no_symlink_ancestors(dest_dir, &rel_path, archive_path)?;
                let link_target = entry
                    .link_name()
                    .map_err(|e| format!("invalid hardlink target in {}: {e}", archive_path.display()))?
                    .ok_or_else(|| {
                        format!(
                            "hardlink entry {} missing target in {}",
                            rel_path.display(),
                            archive_path.display()
                        )
                    })?
                    .into_owned();
                let rel_link_target = clean_relative_tar_path(&link_target, archive_path)?;
                if rel_link_target.as_os_str().is_empty() {
                    return Err(format!(
                        "empty hardlink target for {} in {}",
                        rel_path.display(),
                        archive_path.display()
                    ));
                }
                ensure_no_symlink_ancestors(dest_dir, &rel_link_target, archive_path)?;
                let src = dest_dir.join(&rel_link_target);
                let src_meta = fs::symlink_metadata(&src).map_err(|e| {
                    format!(
                        "hardlink target {} missing in {}: {e}",
                        rel_link_target.display(),
                        archive_path.display()
                    )
                })?;
                if src_meta.file_type().is_symlink() || !src_meta.is_file() {
                    return Err(format!(
                        "refusing hardlink to non-regular file {} in {}",
                        rel_link_target.display(),
                        archive_path.display()
                    ));
                }
                let canonical_src = fs::canonicalize(&src).map_err(|e| {
                    format!(
                        "failed to canonicalize hardlink target {}: {e}",
                        src.display()
                    )
                })?;
                if !canonical_src.starts_with(&canonical_root) {
                    return Err(format!(
                        "refusing hardlink escaping extraction root: {} -> {} in {}",
                        rel_path.display(),
                        link_target.display(),
                        archive_path.display()
                    ));
                }
                let target = dest_dir.join(&rel_path);
                if let Some(parent) = target.parent() {
                    fs::create_dir_all(parent)
                        .map_err(|e| format!("failed to create {}: {e}", parent.display()))?;
                }
                if fs::symlink_metadata(&target).is_ok() {
                    let _ = fs::remove_file(&target);
                }
                fs::hard_link(&canonical_src, &target).map_err(|e| {
                    format!(
                        "failed to create hardlink {} -> {}: {e}",
                        target.display(),
                        canonical_src.display()
                    )
                })?;
            }
            EntryType::Char | EntryType::Block | EntryType::Fifo => {
                return Err(format!(
                    "refusing special device/FIFO entry {} in {}",
                    rel_path.display(),
                    archive_path.display()
                ));
            }
            other => {
                return Err(format!(
                    "refusing unsupported tar entry type {other:?} for {} in {}",
                    rel_path.display(),
                    archive_path.display()
                ));
            }
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Write;
    use std::net::TcpListener;
    use std::thread;

    fn spawn_http_once(body: Vec<u8>, content_length_override: Option<usize>) -> String {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = listener.local_addr().unwrap();
        thread::spawn(move || {
            if let Ok((mut stream, _)) = listener.accept() {
                let mut req = [0u8; 1024];
                let _ = stream.read(&mut req);
                let len = content_length_override.unwrap_or(body.len());
                let header = format!(
                    "HTTP/1.1 200 OK\r\nContent-Length: {len}\r\nConnection: close\r\n\r\n"
                );
                let _ = stream.write_all(header.as_bytes());
                let _ = stream.write_all(&body);
                let _ = stream.flush();
            }
        });
        format!("http://127.0.0.1:{}/lerp-test.tar", addr.port())
    }

    #[test]
    fn url_and_sha256_and_filename_validation() {
        assert!(validate_http_url("https://example.com/a.tar.zst", false).is_ok());
        assert!(validate_http_url("http://example.com/a.tar.zst", false).is_err());
        assert!(validate_http_url("http://127.0.0.1:8080/a.tar.zst", true).is_ok());
        assert!(validate_http_url("file:///etc/passwd", true).is_err());
        assert!(validate_http_url("https://example.com/bad url", false).is_err());

        let valid_sha = "A".repeat(64);
        assert_eq!(validate_sha256_hex(&valid_sha).unwrap(), "a".repeat(64));
        assert!(validate_sha256_hex("deadbeef").is_err());
        assert!(validate_sha256_hex(&"z".repeat(64)).is_err());

        assert_eq!(
            sanitize_download_filename("https://example.com/dl/runtime-1.0.tar.zst?sig=1#top", "runtime")
                .unwrap(),
            "runtime-1.0.tar.zst"
        );
        assert_eq!(
            sanitize_download_filename("https://example.com/dl/", "runtime").unwrap(),
            "runtime"
        );
        assert!(sanitize_download_filename("https://example.com/..", "runtime").is_err());
        assert!(sanitize_download_filename("https://example.com/-evil.tar", "runtime").is_err());
        assert!(sanitize_download_filename("https://example.com/.hidden", "runtime").is_err());
        assert!(sanitize_download_filename("https://example.com/a..b.tar", "runtime").is_err());
    }

    #[test]
    fn remote_artifact_fails_closed_without_sha256_and_enforces_http_policy() {
        let tmp = PrivateTempDir::new("lerp-archive-remote").unwrap();
        let art_missing_sha = ManifestArtifact {
            url: "https://example.com/runtime.tar.zst".to_string(),
            sha256: None,
        };
        let err = resolve_artifact(
            None,
            Some(&art_missing_sha),
            None,
            tmp.path(),
            "runtime",
            true,
            false,
        )
        .unwrap_err();
        assert!(err.contains("missing a required sha256"), "unexpected err: {err}");

        let art_http = ManifestArtifact {
            url: "http://example.com/runtime.tar.zst".to_string(),
            sha256: Some("0".repeat(64)),
        };
        let err = resolve_artifact(
            None,
            Some(&art_http),
            None,
            tmp.path(),
            "runtime",
            true,
            false,
        )
        .unwrap_err();
        assert!(err.contains("plaintext HTTP"), "unexpected err: {err}");
    }

    #[test]
    fn http_download_enforces_insecure_opt_in_and_size_limit() {
        let tmp = PrivateTempDir::new("lerp-archive-http").unwrap();
        let payload = b"hello lerp archive bytes".to_vec();
        let url = spawn_http_once(payload.clone(), None);
        let dest = tmp.path().join("ok.tar");

        assert!(http_download_file_with_limit(&url, &dest, false, 1024).is_err());
        http_download_file_with_limit(&url, &dest, true, 1024).unwrap();
        assert_eq!(fs::read(&dest).unwrap(), payload);

        let url_big = spawn_http_once(vec![b'x'; 256], None);
        let dest_big = tmp.path().join("big.tar");
        let err = http_download_file_with_limit(&url_big, &dest_big, true, 64).unwrap_err();
        assert!(err.contains("size limit"), "unexpected err: {err}");
        assert!(!dest_big.exists());
    }

    #[test]
    fn tar_extraction_strips_suid_allows_safe_links_and_blocks_escapes_and_specials() {
        let tmp = PrivateTempDir::new("lerp-archive-tar").unwrap();

        // Valid archive: setuid/setgid bits stripped, internal links allowed.
        let mut buf = Vec::new();
        {
            let mut builder = tar::Builder::new(&mut buf);
            let mut h = tar::Header::new_gnu();
            h.set_size(4);
            h.set_mode(0o6755);
            h.set_cksum();
            builder.append_data(&mut h, "bin/tool", &b"data"[..]).unwrap();

            let mut link_h = tar::Header::new_gnu();
            link_h.set_entry_type(EntryType::Symlink);
            link_h.set_size(0);
            link_h.set_mode(0o777);
            builder
                .append_link(&mut link_h, "bin/alias", "../bin/tool")
                .unwrap();

            let mut hard_h = tar::Header::new_gnu();
            hard_h.set_entry_type(EntryType::Link);
            hard_h.set_size(0);
            builder
                .append_link(&mut hard_h, "bin/hard", "bin/tool")
                .unwrap();
            builder.finish().unwrap();
        }
        let ok_dest = tmp.path().join("ok");
        unpack_tar_reader(buf.as_slice(), &ok_dest, Path::new("ok.tar")).unwrap();
        let mode = fs::metadata(ok_dest.join("bin/tool")).unwrap().permissions().mode() & 0o7777;
        assert_eq!(mode, 0o755);
        assert_eq!(fs::read_link(ok_dest.join("bin/alias")).unwrap(), PathBuf::from("../bin/tool"));
        assert_eq!(fs::read(ok_dest.join("bin/hard")).unwrap(), b"data");

        // Symlink escaping destination root.
        let mut sym_escape = Vec::new();
        {
            let mut builder = tar::Builder::new(&mut sym_escape);
            let mut h = tar::Header::new_gnu();
            h.set_entry_type(EntryType::Symlink);
            h.set_size(0);
            builder
                .append_link(&mut h, "a/escape", "../../outside")
                .unwrap();
            builder.finish().unwrap();
        }
        assert!(unpack_tar_reader(
            sym_escape.as_slice(),
            &tmp.path().join("sym-esc"),
            Path::new("sym-esc.tar"),
        )
        .is_err());

        // Absolute symlink.
        let mut sym_abs = Vec::new();
        {
            let mut builder = tar::Builder::new(&mut sym_abs);
            let mut h = tar::Header::new_gnu();
            h.set_entry_type(EntryType::Symlink);
            h.set_size(0);
            builder
                .append_link(&mut h, "abs", "/etc/passwd")
                .unwrap();
            builder.finish().unwrap();
        }
        assert!(unpack_tar_reader(
            sym_abs.as_slice(),
            &tmp.path().join("sym-abs"),
            Path::new("sym-abs.tar"),
        )
        .is_err());

        // FIFO entry.
        let mut fifo_tar = Vec::new();
        {
            let mut builder = tar::Builder::new(&mut fifo_tar);
            let mut h = tar::Header::new_gnu();
            h.set_entry_type(EntryType::Fifo);
            h.set_size(0);
            h.set_mode(0o644);
            h.set_cksum();
            builder.append_data(&mut h, "pipe", &[][..]).unwrap();
            builder.finish().unwrap();
        }
        assert!(unpack_tar_reader(
            fifo_tar.as_slice(),
            &tmp.path().join("fifo"),
            Path::new("fifo.tar"),
        )
        .is_err());

        // Path traversal with `..`.
        let mut dotdot_tar = Vec::new();
        {
            let mut h = tar::Header::new_gnu();
            h.set_size(3);
            h.set_mode(0o644);
            h.as_gnu_mut().unwrap().name[..8].copy_from_slice(b"../pwned");
            h.set_cksum();
            dotdot_tar.extend_from_slice(h.as_bytes());
            let mut block = [0u8; 512];
            block[..3].copy_from_slice(b"bad");
            dotdot_tar.extend_from_slice(&block);
            dotdot_tar.extend_from_slice(&[0u8; 1024]);
        }
        assert!(unpack_tar_reader(
            dotdot_tar.as_slice(),
            &tmp.path().join("dotdot"),
            Path::new("dotdot.tar"),
        )
        .is_err());

        // Hardlink outside extraction root.
        let mut hard_escape = Vec::new();
        {
            let mut h = tar::Header::new_gnu();
            h.set_entry_type(EntryType::Link);
            h.set_size(0);
            h.as_gnu_mut().unwrap().name[..4].copy_from_slice(b"link");
            h.as_gnu_mut().unwrap().linkname[..11].copy_from_slice(b"../outside!");
            h.set_cksum();
            hard_escape.extend_from_slice(h.as_bytes());
            hard_escape.extend_from_slice(&[0u8; 1024]);
        }
        assert!(unpack_tar_reader(
            hard_escape.as_slice(),
            &tmp.path().join("hard-esc"),
            Path::new("hard-esc.tar"),
        )
        .is_err());

        // Writing through an unpacked symlink directory.
        let mut sym_dir_tar = Vec::new();
        {
            let mut builder = tar::Builder::new(&mut sym_dir_tar);
            let mut d = tar::Header::new_gnu();
            d.set_entry_type(EntryType::Directory);
            d.set_size(0);
            d.set_mode(0o755);
            d.set_cksum();
            builder.append_data(&mut d, "real", &[][..]).unwrap();

            let mut l = tar::Header::new_gnu();
            l.set_entry_type(EntryType::Symlink);
            l.set_size(0);
            builder.append_link(&mut l, "aliasdir", "real").unwrap();

            let mut f = tar::Header::new_gnu();
            f.set_size(3);
            f.set_mode(0o644);
            f.set_cksum();
            builder.append_data(&mut f, "aliasdir/file", &b"abc"[..]).unwrap();
            builder.finish().unwrap();
        }
        assert!(unpack_tar_reader(
            sym_dir_tar.as_slice(),
            &tmp.path().join("sym-dir"),
            Path::new("sym-dir.tar"),
        )
        .is_err());
    }

    #[test]
    fn unpack_archive_atomic_makes_final_dir_world_traversable() {
        let tmp = PrivateTempDir::new("lerp-archive-mode").unwrap();
        let archive_path = tmp.path().join("pkg.tar");
        {
            let file = File::create(&archive_path).unwrap();
            let mut builder = tar::Builder::new(file);
            let mut f = tar::Header::new_gnu();
            f.set_size(4);
            f.set_mode(0o755);
            f.set_cksum();
            builder.append_data(&mut f, "bin/app", &b"exec"[..]).unwrap();
            builder.finish().unwrap();
        }
        let final_dir = tmp.path().join("releases/1.0/runtime");
        unpack_archive_atomic(&archive_path, &final_dir, None).unwrap();
        let mode = fs::metadata(&final_dir).unwrap().permissions().mode() & 0o777;
        assert_eq!(mode, 0o755, "final extracted dir must be 0755, not 0700");
        assert!(final_dir.join("bin/app").is_file());
    }
}
