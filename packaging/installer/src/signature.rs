use crate::archive::http_get_bytes_with_policy;
use minisign_verify::{PublicKey, Signature};
use std::fs;
use std::path::PathBuf;

/// Compile-time release Minisign public key (set via `LERP_MINISIGN_PUBKEY` during release builds).
pub const EMBEDDED_MINISIGN_PUBKEY: Option<&str> = option_env!("LERP_MINISIGN_PUBKEY");

fn normalize_pubkey(raw: &str) -> Option<String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return None;
    }
    // Accept either a raw base64 Minisign public key or a 2-line `minisign.pub` file body.
    for line in trimmed.lines() {
        let l = line.trim();
        if !l.is_empty() && !l.starts_with("untrusted comment:") {
            return Some(l.to_string());
        }
    }
    None
}

pub fn resolve_pubkey(override_key: Option<&str>) -> Option<String> {
    if let Some(raw) = override_key {
        if let Some(key) = normalize_pubkey(raw) {
            return Some(key);
        }
    }
    if let Ok(env_key) = std::env::var("LERP_MINISIGN_PUBKEY") {
        if let Some(key) = normalize_pubkey(&env_key) {
            return Some(key);
        }
    }
    EMBEDDED_MINISIGN_PUBKEY.and_then(normalize_pubkey)
}

pub fn verify_bytes_with_pubkey(
    payload: &[u8],
    signature_text: &str,
    pubkey_raw: &str,
) -> Result<(), String> {
    let key_b64 = normalize_pubkey(pubkey_raw)
        .ok_or_else(|| "Minisign public key is empty".to_string())?;
    let pk = PublicKey::from_base64(&key_b64)
        .map_err(|e| format!("invalid Minisign public key: {e}"))?;
    let sig = Signature::decode(signature_text)
        .map_err(|e| format!("invalid Minisign signature: {e}"))?;
    pk.verify(payload, &sig, false)
        .map_err(|e| format!("Minisign signature verification failed: {e}"))
}

/// Verify `release-manifest.json` bytes against `<source>.minisig` when a public key
/// is configured or `--require-signature` is enabled.
///
/// Returns `Ok(true)` if cryptographically verified, `Ok(false)` if verification was
/// skipped (no key configured and not required, or local manifest without sidecar when
/// not required), or `Err` on any missing/invalid signature.
pub fn verify_manifest_bytes(
    source: &str,
    payload: &[u8],
    allow_insecure_http: bool,
    pubkey_override: Option<&str>,
    require_signature: bool,
) -> Result<bool, String> {
    let effective_key = resolve_pubkey(pubkey_override);
    let is_remote = source.starts_with("http://") || source.starts_with("https://");

    if require_signature && effective_key.is_none() {
        return Err(
            "manifest signature verification is required, but no Minisign public key is configured \
             (pass --minisign-pubkey, set LERP_MINISIGN_PUBKEY, or use a signed official lerp-up build)"
                .to_string(),
        );
    }

    let Some(pubkey) = effective_key else {
        return Ok(false);
    };

    if is_remote {
        let sig_url = format!("{source}.minisig");
        let sig_bytes = http_get_bytes_with_policy(&sig_url, allow_insecure_http)
            .map_err(|e| format!("failed to fetch manifest signature {sig_url}: {e}"))?;
        let sig_text = std::str::from_utf8(&sig_bytes)
            .map_err(|e| format!("manifest signature {sig_url} is not valid UTF-8: {e}"))?;
        verify_bytes_with_pubkey(payload, sig_text, &pubkey)?;
        return Ok(true);
    }

    let sig_path = PathBuf::from(format!("{source}.minisig"));
    if sig_path.is_file() {
        let sig_text = fs::read_to_string(&sig_path)
            .map_err(|e| format!("failed to read {}: {e}", sig_path.display()))?;
        verify_bytes_with_pubkey(payload, &sig_text, &pubkey)?;
        return Ok(true);
    }

    if require_signature {
        return Err(format!(
            "missing required Minisign signature file {}",
            sig_path.display()
        ));
    }

    Ok(false)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::fs_ops::PrivateTempDir;

    // Official minisign-verify test vector (payload = b"test").
    const TEST_PUBKEY: &str = "RWQf6LRCGA9i53mlYecO4IzT51TGPpvWucNSCh1CBM0QTaLn73Y7GFO3";
    const WRONG_PUBKEY: &str = "RWT+z8mV7H0lF2S1/h+7k1b2u+d8a9f8g7h6j5k4l3m2n1o0p9q8r7s6";
    const TEST_SIG: &str = "untrusted comment: signature from minisign secret key\n\
RUQf6LRCGA9i559r3g7V1qNyJDApGip8MfqcadIgT9CuhV3EMhHoN1mGTkUidF/z7SrlQgXdy8ofjb7bNJJylDOocrCo8KLzZwo=\n\
trusted comment: timestamp:1633700835\tfile:test\tprehashed\n\
wLMDjy9FLAuxZ3q4NlEvkgtyhrr0gtTu6KC4KBJdITbbOeAi1zBIYo0v4iTgt8jJpIidRJnp94ABQkJAgAooBQ==\n";

    #[test]
    fn valid_signature_passes_for_raw_and_two_line_pubkey() {
        verify_bytes_with_pubkey(b"test", TEST_SIG, TEST_PUBKEY)
            .expect("valid minisign vector should verify");

        let two_line = format!("untrusted comment: lerp release key\n{TEST_PUBKEY}\n");
        verify_bytes_with_pubkey(b"test", TEST_SIG, &two_line)
            .expect("two-line minisign.pub format should verify");
    }

    #[test]
    fn tampered_payload_wrong_key_and_malformed_sig_all_fail() {
        assert!(verify_bytes_with_pubkey(b"tampered", TEST_SIG, TEST_PUBKEY).is_err());
        assert!(verify_bytes_with_pubkey(b"test", TEST_SIG, WRONG_PUBKEY).is_err());
        assert!(verify_bytes_with_pubkey(b"test", "not a signature", TEST_PUBKEY).is_err());
    }

    #[test]
    fn local_manifest_signature_enforcement() {
        let dir = PrivateTempDir::new("lerp-sig-test").unwrap();
        let manifest_path = dir.path().join("release-manifest.json");
        let sig_path = dir.path().join("release-manifest.json.minisig");
        fs::write(&manifest_path, b"test").unwrap();

        // Missing key + require_signature -> error
        let err = verify_manifest_bytes(
            manifest_path.to_str().unwrap(),
            b"test",
            false,
            None,
            true,
        )
        .unwrap_err();
        assert!(err.contains("no Minisign public key"));

        // Key present + missing sidecar + require_signature -> error
        let err = verify_manifest_bytes(
            manifest_path.to_str().unwrap(),
            b"test",
            false,
            Some(TEST_PUBKEY),
            true,
        )
        .unwrap_err();
        assert!(err.contains("missing required Minisign signature"));

        // Valid sidecar verifies
        fs::write(&sig_path, TEST_SIG).unwrap();
        assert!(verify_manifest_bytes(
            manifest_path.to_str().unwrap(),
            b"test",
            false,
            Some(TEST_PUBKEY),
            true,
        )
        .unwrap());

        // Tampered payload fails even when require_signature is false (sidecar present)
        assert!(verify_manifest_bytes(
            manifest_path.to_str().unwrap(),
            b"tampered",
            false,
            Some(TEST_PUBKEY),
            false,
        )
        .is_err());
    }
}
