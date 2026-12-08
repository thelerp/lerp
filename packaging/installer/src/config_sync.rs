use crate::ledger::{copy_dir_recursive, ConfigMode};
use serde::{Deserialize, Serialize};
use std::fs;
use std::path::{Path, PathBuf};

pub const USER_BLOCK_START: &str = "-- >>> Lerp user block >>>";
pub const USER_BLOCK_END: &str = "-- <<< Lerp user block <<<";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum HyprFileRole {
    None,
    HyprlandEntry,
    UserLocal,
    Managed,
}

fn hypr_file_role(hypr_rel: &Path) -> HyprFileRole {
    if hypr_rel == Path::new("hyprland.lua") {
        HyprFileRole::HyprlandEntry
    } else if hypr_rel == Path::new("conf.d/99-local.lua") {
        HyprFileRole::UserLocal
    } else {
        HyprFileRole::Managed
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct BackupRecord {
    backup_rel: PathBuf,
    original_dest: PathBuf,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct BackupManifest {
    records: Vec<BackupRecord>,
}

/// Preserves user customizations inside `-- >>> Lerp user block >>>` ... `-- <<< Lerp user block <<<`.
/// Returns `None` if the existing file does not contain valid markers in order (caller writes `.new`).
pub fn merge_user_block(existing: &str, new_template: &str) -> Option<String> {
    let existing_block = extract_user_block(existing)?;

    if let Some((start_idx, end_idx)) =
        find_marked_span(new_template, USER_BLOCK_START, USER_BLOCK_END)
    {
        let mut out = String::with_capacity(new_template.len() + existing_block.len());
        out.push_str(&new_template[..start_idx]);
        out.push_str(&existing_block);
        out.push_str(&new_template[end_idx..]);
        Some(out)
    } else {
        let mut out = new_template.to_string();
        if !out.ends_with('\n') && !out.is_empty() {
            out.push('\n');
        }
        if !out.is_empty() {
            out.push('\n');
        }
        out.push_str(&existing_block);
        if !out.ends_with('\n') {
            out.push('\n');
        }
        Some(out)
    }
}

fn extract_user_block(existing: &str) -> Option<String> {
    let (es, ee) = find_marked_span(existing, USER_BLOCK_START, USER_BLOCK_END)?;
    Some(existing[es..ee].to_string())
}

fn find_marked_span(text: &str, start_marker: &str, end_marker: &str) -> Option<(usize, usize)> {
    let start_line_pos = text.find(start_marker)?;
    let line_start = text[..start_line_pos]
        .rfind('\n')
        .map_or(0, |idx| idx + 1);
    let after_start = start_line_pos + start_marker.len();
    let end_marker_rel = text[after_start..].find(end_marker)?;
    let end_marker_pos = after_start + end_marker_rel;
    let line_end = text[end_marker_pos..]
        .find('\n')
        .map_or(text.len(), |idx| end_marker_pos + idx + 1);
    Some((line_start, line_end))
}

pub fn sync_desktop_configs(
    desktop_dir: &Path,
    config_home: &Path,
    data_home: &Path,
    config_mode: ConfigMode,
    backup_root: &Path,
) -> Result<bool, String> {
    let mut records = Vec::new();
    let mut files_to_sync: Vec<(PathBuf, PathBuf, HyprFileRole)> = Vec::new();

    for (src_sub, is_config) in [
        ("config", true),
        (".config", true),
        ("share", false),
        (".local/share", false),
    ] {
        let root = desktop_dir.join(src_sub);
        if root.is_dir() {
            collect_files_recursive(&root, &root, &mut |rel, src_file| {
                let role = if is_config {
                    rel.strip_prefix("hypr")
                        .map_or(HyprFileRole::None, hypr_file_role)
                } else {
                    HyprFileRole::None
                };
                let is_hypr = role != HyprFileRole::None;
                let dest = if is_config {
                    if is_hypr && config_mode == ConfigMode::Isolated {
                        config_home.join("lerp").join(rel)
                    } else {
                        config_home.join(rel)
                    }
                } else {
                    data_home.join(rel)
                };
                files_to_sync.push((src_file.to_path_buf(), dest, role));
            })?;
        }
    }

    if !desktop_dir.join("config").exists() && !desktop_dir.join(".config").exists() {
        for top in ["hypr", "lerp"] {
            let root = desktop_dir.join(top);
            if root.is_dir() {
                collect_files_recursive(&root, &root, &mut |rel, src_file| {
                    let role = if top == "hypr" {
                        hypr_file_role(rel)
                    } else {
                        HyprFileRole::None
                    };
                    let is_hypr = role != HyprFileRole::None;
                    let dest = if is_hypr && config_mode == ConfigMode::Isolated {
                        config_home.join("lerp/hypr").join(rel)
                    } else {
                        config_home.join(top).join(rel)
                    };
                    files_to_sync.push((src_file.to_path_buf(), dest, role));
                })?;
            }
        }
    }

    let mut backup_idx = 0usize;
    for (src, dest, role) in files_to_sync {
        if let Some(parent) = dest.parent() {
            fs::create_dir_all(parent)
                .map_err(|e| format!("failed to create {}: {e}", parent.display()))?;
        }

        if dest.exists() {
            if role == HyprFileRole::UserLocal {
                continue;
            }
            let rel_backup = if let Ok(r) = dest.strip_prefix(config_home) {
                PathBuf::from("config").join(r)
            } else if let Ok(r) = dest.strip_prefix(data_home) {
                PathBuf::from("data").join(r)
            } else {
                backup_idx += 1;
                PathBuf::from(format!("misc/{backup_idx}"))
            };
            let backup_dest = backup_root.join(&rel_backup);
            if let Some(bp) = backup_dest.parent() {
                fs::create_dir_all(bp)
                    .map_err(|e| format!("failed to create {}: {e}", bp.display()))?;
            }
            fs::copy(&dest, &backup_dest).map_err(|e| {
                format!(
                    "failed to backup {} -> {}: {e}",
                    dest.display(),
                    backup_dest.display()
                )
            })?;
            records.push(BackupRecord {
                backup_rel: rel_backup,
                original_dest: dest.clone(),
            });

            if role == HyprFileRole::HyprlandEntry && config_mode == ConfigMode::Merge {
                if let (Ok(existing_str), Ok(new_str)) =
                    (fs::read_to_string(&dest), fs::read_to_string(&src))
                {
                    if let Some(merged) = merge_user_block(&existing_str, &new_str) {
                        fs::write(&dest, merged).map_err(|e| {
                            format!("failed to write merged {}: {e}", dest.display())
                        })?;
                    } else {
                        let new_path = PathBuf::from(format!("{}.new", dest.display()));
                        fs::copy(&src, &new_path).map_err(|e| {
                            format!("failed to write {}: {e}", new_path.display())
                        })?;
                    }
                    continue;
                }
            }
        }

        fs::copy(&src, &dest).map_err(|e| {
            format!("failed to copy {} -> {}: {e}", src.display(), dest.display())
        })?;
    }

    if !records.is_empty() {
        let manifest = BackupManifest { records };
        let json = serde_json::to_string_pretty(&manifest)
            .map_err(|e| format!("failed to serialize backup manifest: {e}"))?;
        fs::write(backup_root.join("backup-manifest.json"), json)
            .map_err(|e| format!("failed to write backup-manifest.json: {e}"))?;
        Ok(true)
    } else {
        Ok(false)
    }
}

fn collect_files_recursive<F: FnMut(&Path, &Path)>(
    root: &Path,
    cur: &Path,
    cb: &mut F,
) -> Result<(), String> {
    let entries = fs::read_dir(cur)
        .map_err(|e| format!("failed to read {}: {e}", cur.display()))?;
    for entry in entries {
        let entry = entry.map_err(|e| e.to_string())?;
        let path = entry.path();
        let ty = entry.file_type().map_err(|e| e.to_string())?;
        if ty.is_dir() {
            collect_files_recursive(root, &path, cb)?;
        } else if ty.is_file() {
            let rel = path.strip_prefix(root).map_err(|e| e.to_string())?;
            cb(rel, &path);
        }
    }
    Ok(())
}

pub fn restore_backup_snapshot(
    backup_root: &Path,
    config_home: &Path,
    data_home: &Path,
) -> Result<(), String> {
    let manifest_path = backup_root.join("backup-manifest.json");
    if manifest_path.is_file() {
        let raw = fs::read_to_string(&manifest_path)
            .map_err(|e| format!("failed to read {}: {e}", manifest_path.display()))?;
        let manifest: BackupManifest = serde_json::from_str(&raw)
            .map_err(|e| format!("failed to parse {}: {e}", manifest_path.display()))?;
        for rec in manifest.records {
            let src = backup_root.join(&rec.backup_rel);
            if src.is_file() {
                if let Some(p) = rec.original_dest.parent() {
                    fs::create_dir_all(p)
                        .map_err(|e| format!("failed to create {}: {e}", p.display()))?;
                }
                fs::copy(&src, &rec.original_dest).map_err(|e| {
                    format!(
                        "failed to restore {} -> {}: {e}",
                        src.display(),
                        rec.original_dest.display()
                    )
                })?;
            }
        }
        return Ok(());
    }

    if backup_root.join("config").is_dir() {
        copy_dir_recursive(&backup_root.join("config"), config_home)
            .map_err(|e| format!("failed to restore config backup: {e}"))?;
    }
    if backup_root.join("data").is_dir() {
        copy_dir_recursive(&backup_root.join("data"), data_home)
            .map_err(|e| format!("failed to restore data backup: {e}"))?;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn merge_user_block_preserves_lua_markers() {
        let existing = "\
-- header
hl.monitor({ output = \"DP-1\", mode = \"preferred\", position = \"auto\", scale = 1 })

-- >>> Lerp user block >>>
hl.bind(\"SUPER + Return\", hl.dsp.exec_cmd(\"kitty\"))
-- <<< Lerp user block <<<

-- trailing
";
        let template_with_markers = "\
-- new lerp template v2
hl.monitor({ output = \"DP-1\", mode = \"preferred\", position = \"auto\", scale = 1.25 })

-- >>> Lerp user block >>>
-- default placeholder
-- <<< Lerp user block <<<
";
        let merged = merge_user_block(existing, template_with_markers).expect("markers present");
        assert!(merged.contains("scale = 1.25"));
        assert!(merged.contains("hl.bind(\"SUPER + Return\", hl.dsp.exec_cmd(\"kitty\"))"));
        assert!(!merged.contains("-- default placeholder"));

        let template_without_markers = "-- new template without markers\nhl.config({})\n";
        let appended =
            merge_user_block(existing, template_without_markers).expect("markers in existing");
        assert!(appended.contains("hl.config({})"));
        assert!(appended.contains("hl.bind(\"SUPER + Return\", hl.dsp.exec_cmd(\"kitty\"))"));

        let no_markers = "hl.config({})\n";
        assert_eq!(merge_user_block(no_markers, template_with_markers), None);
    }

    #[test]
    fn sync_desktop_configs_scopes_merge_to_hyprland_lua_and_preserves_99_local() {
        let tmp = std::env::temp_dir().join(format!(
            "lerp-config-sync-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&tmp);
        let desktop = tmp.join("desktop");
        let cfg = tmp.join("config");
        let data = tmp.join("data");
        let backup = tmp.join("backup");

        fs::create_dir_all(desktop.join("config/hypr/conf.d")).unwrap();
        fs::write(
            desktop.join("config/hypr/hyprland.lua"),
            "-- template v2\n-- >>> Lerp user block >>>\n-- placeholder\n-- <<< Lerp user block <<<\n",
        )
        .unwrap();
        fs::write(desktop.join("config/hypr/lerp.lua"), "-- upstream lerp.lua v2\n").unwrap();
        fs::write(
            desktop.join("config/hypr/conf.d/50-look-and-feel.lua"),
            "-- upstream look v2\n",
        )
        .unwrap();
        fs::write(
            desktop.join("config/hypr/conf.d/99-local.lua"),
            "-- upstream default 99-local\n",
        )
        .unwrap();

        fs::create_dir_all(cfg.join("hypr/conf.d")).unwrap();
        fs::write(
            cfg.join("hypr/hyprland.lua"),
            "-- old v1\n-- >>> Lerp user block >>>\nlocal mine = true\n-- <<< Lerp user block <<<\n",
        )
        .unwrap();
        fs::write(cfg.join("hypr/lerp.lua"), "-- old lerp.lua v1\n").unwrap();
        fs::write(
            cfg.join("hypr/conf.d/50-look-and-feel.lua"),
            "-- old look v1\n",
        )
        .unwrap();
        fs::write(
            cfg.join("hypr/conf.d/99-local.lua"),
            "-- user-owned local overrides\n",
        )
        .unwrap();

        let backed_up =
            sync_desktop_configs(&desktop, &cfg, &data, ConfigMode::Merge, &backup).unwrap();
        assert!(backed_up);

        let hyprland = fs::read_to_string(cfg.join("hypr/hyprland.lua")).unwrap();
        assert!(hyprland.contains("-- template v2"));
        assert!(hyprland.contains("local mine = true"));
        assert!(!hyprland.contains("-- placeholder"));
        assert!(!cfg.join("hypr/hyprland.lua.new").exists());

        // Non-hyprland.lua managed files under hypr/ update cleanly without .new
        assert_eq!(
            fs::read_to_string(cfg.join("hypr/lerp.lua")).unwrap(),
            "-- upstream lerp.lua v2\n"
        );
        assert!(!cfg.join("hypr/lerp.lua.new").exists());
        assert_eq!(
            fs::read_to_string(cfg.join("hypr/conf.d/50-look-and-feel.lua")).unwrap(),
            "-- upstream look v2\n"
        );
        assert!(!cfg.join("hypr/conf.d/50-look-and-feel.lua.new").exists());

        // User-owned conf.d/99-local.lua is never overwritten
        assert_eq!(
            fs::read_to_string(cfg.join("hypr/conf.d/99-local.lua")).unwrap(),
            "-- user-owned local overrides\n"
        );

        // hyprland.lua without markers keeps user file and writes hyprland.lua.new
        fs::write(cfg.join("hypr/hyprland.lua"), "-- custom without markers\n").unwrap();
        sync_desktop_configs(&desktop, &cfg, &data, ConfigMode::Merge, &tmp.join("backup2"))
            .unwrap();
        assert_eq!(
            fs::read_to_string(cfg.join("hypr/hyprland.lua")).unwrap(),
            "-- custom without markers\n"
        );
        assert!(fs::read_to_string(cfg.join("hypr/hyprland.lua.new"))
            .unwrap()
            .contains("-- template v2"));

        let _ = fs::remove_dir_all(&tmp);
    }
}
