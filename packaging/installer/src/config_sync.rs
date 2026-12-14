use crate::ledger::{copy_dir_recursive, ConfigMode};
use serde::{Deserialize, Serialize};
use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};

pub const USER_BLOCK_START: &str = "-- >>> Lerp user block >>>";
pub const USER_BLOCK_END: &str = "-- <<< Lerp user block <<<";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum HyprFileRole {
    None,
    HyprlandEntry,
    Managed,
}

#[derive(Debug, Clone)]
pub struct SyncResult {
    pub backed_up: bool,
    pub synced_files: Vec<PathBuf>,
}

fn hypr_file_role(hypr_rel: &Path) -> HyprFileRole {
    if hypr_rel == Path::new("hyprland.lua") {
        HyprFileRole::HyprlandEntry
    } else {
        HyprFileRole::Managed
    }
}

fn is_only_if_missing_config(rel: &Path) -> bool {
    matches!(
        rel.to_str(),
        Some(
            "hypr/conf.d/99-local.lua"
                | "hypr/hypridle.conf"
                | "gtk-3.0/settings.ini"
                | "gtk-4.0/settings.ini"
        )
    )
}

fn remove_if_symlink(path: &Path) -> Result<(), String> {
    if let Ok(meta) = fs::symlink_metadata(path) {
        if meta.file_type().is_symlink() {
            fs::remove_file(path)
                .map_err(|e| format!("failed to remove symlink {}: {e}", path.display()))?;
        }
    }
    Ok(())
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
    let line_start = text[..start_line_pos].rfind('\n').map_or(0, |idx| idx + 1);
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
) -> Result<SyncResult, String> {
    let mut records = Vec::new();
    let mut synced_files = Vec::new();
    let mut files_to_sync: Vec<(PathBuf, PathBuf, HyprFileRole, bool)> = Vec::new();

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
                let only_if_missing = is_config && is_only_if_missing_config(rel);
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
                files_to_sync.push((src_file.to_path_buf(), dest, role, only_if_missing));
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
                    let config_rel = Path::new(top).join(rel);
                    let only_if_missing = is_only_if_missing_config(&config_rel);
                    let is_hypr = role != HyprFileRole::None;
                    let dest = if is_hypr && config_mode == ConfigMode::Isolated {
                        config_home.join("lerp/hypr").join(rel)
                    } else {
                        config_home.join(top).join(rel)
                    };
                    files_to_sync.push((src_file.to_path_buf(), dest, role, only_if_missing));
                })?;
            }
        }
    }

    let mut backup_idx = 0usize;
    for (src, dest, role, only_if_missing) in files_to_sync {
        if let Some(parent) = dest.parent() {
            fs::create_dir_all(parent)
                .map_err(|e| format!("failed to create {}: {e}", parent.display()))?;
        }

        let dest_exists = dest.exists();
        if only_if_missing && (dest_exists || fs::symlink_metadata(&dest).is_ok()) {
            continue;
        }

        if dest_exists {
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

            if role == HyprFileRole::HyprlandEntry {
                if let (Ok(existing_str), Ok(new_str)) =
                    (fs::read_to_string(&dest), fs::read_to_string(&src))
                {
                    if let Some(merged) = merge_user_block(&existing_str, &new_str) {
                        remove_if_symlink(&dest)?;
                        crate::fs_ops::atomic_write_file(&dest, merged.as_bytes(), None).map_err(
                            |e| format!("failed to write merged {}: {e}", dest.display()),
                        )?;
                        synced_files.push(dest);
                        continue;
                    } else if config_mode == ConfigMode::Merge {
                        let new_path = PathBuf::from(format!("{}.new", dest.display()));
                        remove_if_symlink(&new_path)?;
                        fs::copy(&src, &new_path)
                            .map_err(|e| format!("failed to write {}: {e}", new_path.display()))?;
                        synced_files.push(new_path);
                        continue;
                    }
                }
            }
        }

        remove_if_symlink(&dest)?;
        fs::copy(&src, &dest).map_err(|e| {
            format!(
                "failed to copy {} -> {}: {e}",
                src.display(),
                dest.display()
            )
        })?;
        // Omit user-owned seed files from installed_files so non-purge uninstall preserves edits.
        if !only_if_missing {
            synced_files.push(dest);
        }
    }

    // Prune stale files/dirs inside Lerp-owned code trees that are present in this desktop payload
    // (never touches user configs/plugins/99-local.lua; pruned files are backed up for rollback).
    let expected_files: HashSet<PathBuf> = synced_files.iter().cloned().collect();
    let mut managed_trees: Vec<(PathBuf, PathBuf)> = Vec::new();
    for shell in crate::manifest::shell_configs() {
        for sub in ["config", ".config"] {
            let src_tree = desktop_dir.join(sub).join("quickshell").join(shell);
            if src_tree.is_dir() {
                managed_trees.push((src_tree, config_home.join("quickshell").join(shell)));
                break;
            }
        }
    }
    for data_rel in ["lerp/qml/Lerp/Core", "lerp/greeter"] {
        for sub in ["share", ".local/share"] {
            let src_tree = desktop_dir.join(sub).join(data_rel);
            if src_tree.is_dir() {
                managed_trees.push((src_tree, data_home.join(data_rel)));
                break;
            }
        }
    }
    for (_src_tree, dest_tree) in managed_trees {
        if dest_tree.is_dir() {
            prune_stale_tree(
                &dest_tree,
                &expected_files,
                config_home,
                data_home,
                backup_root,
                &mut backup_idx,
                &mut records,
            )?;
        }
    }

    let backed_up = if !records.is_empty() {
        let manifest = BackupManifest { records };
        let json = serde_json::to_string_pretty(&manifest)
            .map_err(|e| format!("failed to serialize backup manifest: {e}"))?;
        fs::write(backup_root.join("backup-manifest.json"), json)
            .map_err(|e| format!("failed to write backup-manifest.json: {e}"))?;
        true
    } else {
        false
    };
    Ok(SyncResult {
        backed_up,
        synced_files,
    })
}

fn collect_files_recursive<F: FnMut(&Path, &Path)>(
    root: &Path,
    cur: &Path,
    cb: &mut F,
) -> Result<(), String> {
    let entries =
        fs::read_dir(cur).map_err(|e| format!("failed to read {}: {e}", cur.display()))?;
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

fn prune_stale_tree(
    dir: &Path,
    expected_files: &HashSet<PathBuf>,
    config_home: &Path,
    data_home: &Path,
    backup_root: &Path,
    backup_idx: &mut usize,
    records: &mut Vec<BackupRecord>,
) -> Result<(), String> {
    let entries =
        fs::read_dir(dir).map_err(|e| format!("failed to read {}: {e}", dir.display()))?;
    for entry in entries {
        let entry = entry.map_err(|e| e.to_string())?;
        let path = entry.path();
        let ty = entry.file_type().map_err(|e| e.to_string())?;
        if ty.is_symlink() {
            if !expected_files.contains(&path) {
                fs::remove_file(&path).map_err(|e| {
                    format!("failed to remove stale symlink {}: {e}", path.display())
                })?;
            }
        } else if ty.is_dir() {
            prune_stale_tree(
                &path,
                expected_files,
                config_home,
                data_home,
                backup_root,
                backup_idx,
                records,
            )?;
            let is_empty = fs::read_dir(&path)
                .map_err(|e| format!("failed to read {}: {e}", path.display()))?
                .next()
                .is_none();
            if is_empty {
                fs::remove_dir(&path).map_err(|e| {
                    format!("failed to remove empty stale dir {}: {e}", path.display())
                })?;
            }
        } else if ty.is_file() && !expected_files.contains(&path) {
            let rel_backup = if let Ok(r) = path.strip_prefix(config_home) {
                PathBuf::from("config").join(r)
            } else if let Ok(r) = path.strip_prefix(data_home) {
                PathBuf::from("data").join(r)
            } else {
                *backup_idx += 1;
                PathBuf::from(format!("misc/{}", *backup_idx))
            };
            let backup_dest = backup_root.join(&rel_backup);
            if let Some(bp) = backup_dest.parent() {
                fs::create_dir_all(bp)
                    .map_err(|e| format!("failed to create {}: {e}", bp.display()))?;
            }
            fs::copy(&path, &backup_dest).map_err(|e| {
                format!(
                    "failed to backup stale {} -> {}: {e}",
                    path.display(),
                    backup_dest.display()
                )
            })?;
            records.push(BackupRecord {
                backup_rel: rel_backup,
                original_dest: path.clone(),
            });
            fs::remove_file(&path)
                .map_err(|e| format!("failed to prune stale file {}: {e}", path.display()))?;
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
                remove_if_symlink(&rec.original_dest)?;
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
        let tmp =
            std::env::temp_dir().join(format!("lerp-config-sync-test-{}", std::process::id()));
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
        fs::write(
            desktop.join("config/hypr/lerp.lua"),
            "-- upstream lerp.lua v2\n",
        )
        .unwrap();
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

        let res = sync_desktop_configs(&desktop, &cfg, &data, ConfigMode::Merge, &backup).unwrap();
        assert!(res.backed_up);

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
        sync_desktop_configs(
            &desktop,
            &cfg,
            &data,
            ConfigMode::Merge,
            &tmp.join("backup2"),
        )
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

    #[test]
    fn sync_desktop_configs_isolated_preserves_user_block_only_if_missing_and_replaces_symlinks() {
        let tmp = std::env::temp_dir().join(format!(
            "lerp-config-sync-isolated-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&tmp);
        let desktop = tmp.join("desktop");
        let cfg = tmp.join("config");
        let data = tmp.join("data");
        let backup = tmp.join("backup");
        let dotfiles = tmp.join("dotfiles");

        fs::create_dir_all(desktop.join("config/hypr/conf.d")).unwrap();
        fs::create_dir_all(desktop.join("config/gtk-3.0")).unwrap();
        fs::create_dir_all(desktop.join("config/gtk-4.0")).unwrap();
        fs::write(
            desktop.join("config/hypr/hyprland.lua"),
            "-- template v2\n-- >>> Lerp user block >>>\n-- default\n-- <<< Lerp user block <<<\n",
        )
        .unwrap();
        fs::write(
            desktop.join("config/hypr/lerp.lua"),
            "-- upstream lerp.lua v2\n",
        )
        .unwrap();
        fs::write(
            desktop.join("config/hypr/hypridle.conf"),
            "general { lock_cmd = upstream }\n",
        )
        .unwrap();
        fs::write(
            desktop.join("config/hypr/conf.d/99-local.lua"),
            "-- upstream 99-local\n",
        )
        .unwrap();
        fs::write(
            desktop.join("config/gtk-3.0/settings.ini"),
            "[Settings]\nupstream=3\n",
        )
        .unwrap();
        fs::write(
            desktop.join("config/gtk-4.0/settings.ini"),
            "[Settings]\nupstream=4\n",
        )
        .unwrap();

        fs::create_dir_all(cfg.join("lerp/hypr/conf.d")).unwrap();
        fs::create_dir_all(cfg.join("gtk-3.0")).unwrap();
        fs::create_dir_all(cfg.join("gtk-4.0")).unwrap();
        fs::create_dir_all(&dotfiles).unwrap();
        fs::write(
            cfg.join("lerp/hypr/hyprland.lua"),
            "-- old v1\n-- >>> Lerp user block >>>\nlocal isolated_custom = 7\n-- <<< Lerp user block <<<\n",
        )
        .unwrap();
        fs::write(
            cfg.join("lerp/hypr/hypridle.conf"),
            "general { lock_cmd = user }\n",
        )
        .unwrap();
        fs::write(
            cfg.join("lerp/hypr/conf.d/99-local.lua"),
            "-- user isolated local\n",
        )
        .unwrap();
        fs::write(cfg.join("gtk-3.0/settings.ini"), "[Settings]\nuser=3\n").unwrap();
        fs::write(cfg.join("gtk-4.0/settings.ini"), "[Settings]\nuser=4\n").unwrap();

        // Symlinked managed file must be unlinked before writing, never modifying the symlink target.
        let dotfiles_target = dotfiles.join("lerp.lua");
        fs::write(&dotfiles_target, "-- precious dotfiles repo copy\n").unwrap();
        #[cfg(unix)]
        std::os::unix::fs::symlink(&dotfiles_target, cfg.join("lerp/hypr/lerp.lua")).unwrap();

        let res =
            sync_desktop_configs(&desktop, &cfg, &data, ConfigMode::Isolated, &backup).unwrap();
        assert!(res.backed_up);
        assert!(res
            .synced_files
            .contains(&cfg.join("lerp/hypr/hyprland.lua")));
        assert!(res.synced_files.contains(&cfg.join("lerp/hypr/lerp.lua")));
        assert!(!res
            .synced_files
            .contains(&cfg.join("lerp/hypr/hypridle.conf")));
        assert!(!res.synced_files.contains(&cfg.join("gtk-3.0/settings.ini")));

        let hyprland = fs::read_to_string(cfg.join("lerp/hypr/hyprland.lua")).unwrap();
        assert!(hyprland.contains("-- template v2"));
        assert!(hyprland.contains("local isolated_custom = 7"));
        assert!(!hyprland.contains("-- default"));

        assert_eq!(
            fs::read_to_string(cfg.join("lerp/hypr/hypridle.conf")).unwrap(),
            "general { lock_cmd = user }\n"
        );
        assert_eq!(
            fs::read_to_string(cfg.join("lerp/hypr/conf.d/99-local.lua")).unwrap(),
            "-- user isolated local\n"
        );
        assert_eq!(
            fs::read_to_string(cfg.join("gtk-3.0/settings.ini")).unwrap(),
            "[Settings]\nuser=3\n"
        );
        assert_eq!(
            fs::read_to_string(cfg.join("gtk-4.0/settings.ini")).unwrap(),
            "[Settings]\nuser=4\n"
        );

        #[cfg(unix)]
        {
            assert!(!fs::symlink_metadata(cfg.join("lerp/hypr/lerp.lua"))
                .unwrap()
                .file_type()
                .is_symlink());
            assert_eq!(
                fs::read_to_string(cfg.join("lerp/hypr/lerp.lua")).unwrap(),
                "-- upstream lerp.lua v2\n"
            );
            assert_eq!(
                fs::read_to_string(&dotfiles_target).unwrap(),
                "-- precious dotfiles repo copy\n"
            );
        }

        let _ = fs::remove_dir_all(&tmp);
    }

    #[test]
    fn sync_desktop_configs_prunes_stale_managed_trees_and_preserves_user_data() {
        let tmp = std::env::temp_dir().join(format!("lerp-prune-{}", std::process::id()));
        let _ = fs::remove_dir_all(&tmp);
        let desktop = tmp.join("desktop");
        let cfg = tmp.join("cfg");
        let data = tmp.join("data");
        let backup = tmp.join("backup");

        // New release payload: LerpLock dropped Glass.qml + fonts/, Lerp.Core dropped Old.qml.
        fs::create_dir_all(desktop.join("config/quickshell/LerpLock")).unwrap();
        fs::create_dir_all(desktop.join("share/lerp/qml/Lerp/Core")).unwrap();
        fs::write(
            desktop.join("config/quickshell/LerpLock/shell.qml"),
            "import Look.Surface\n",
        )
        .unwrap();
        fs::write(
            desktop.join("share/lerp/qml/Lerp/Core/qmldir"),
            "module Lerp.Core\n",
        )
        .unwrap();

        // Pre-existing nightly install with stale files + user configs that must be preserved.
        fs::create_dir_all(cfg.join("quickshell/LerpLock/fonts")).unwrap();
        fs::create_dir_all(cfg.join("lerp/plugins/my-plugin")).unwrap();
        fs::create_dir_all(data.join("lerp/qml/Lerp/Core")).unwrap();
        fs::write(cfg.join("quickshell/LerpLock/shell.qml"), "// old\n").unwrap();
        fs::write(
            cfg.join("quickshell/LerpLock/Glass.qml"),
            "// stale shadow\n",
        )
        .unwrap();
        fs::write(cfg.join("quickshell/LerpLock/fonts/old.otf"), "font").unwrap();
        fs::write(data.join("lerp/qml/Lerp/Core/Old.qml"), "// stale core\n").unwrap();
        fs::write(cfg.join("lerp/config.json"), "{\"_version\":1}\n").unwrap();
        fs::write(
            cfg.join("lerp/plugins/my-plugin/manifest.json"),
            "{\"id\":\"mine\"}\n",
        )
        .unwrap();

        let res =
            sync_desktop_configs(&desktop, &cfg, &data, ConfigMode::Isolated, &backup).unwrap();
        assert!(res.backed_up);

        // Stale managed files and empty subdirs are gone; new files are in place.
        assert!(!cfg.join("quickshell/LerpLock/Glass.qml").exists());
        assert!(!cfg.join("quickshell/LerpLock/fonts").exists());
        assert!(!data.join("lerp/qml/Lerp/Core/Old.qml").exists());
        assert_eq!(
            fs::read_to_string(cfg.join("quickshell/LerpLock/shell.qml")).unwrap(),
            "import Look.Surface\n"
        );
        assert_eq!(
            fs::read_to_string(data.join("lerp/qml/Lerp/Core/qmldir")).unwrap(),
            "module Lerp.Core\n"
        );

        // User data outside managed trees is untouched.
        assert_eq!(
            fs::read_to_string(cfg.join("lerp/config.json")).unwrap(),
            "{\"_version\":1}\n"
        );
        assert_eq!(
            fs::read_to_string(cfg.join("lerp/plugins/my-plugin/manifest.json")).unwrap(),
            "{\"id\":\"mine\"}\n"
        );

        // Rollback snapshot restores even the pruned stale files cleanly.
        restore_backup_snapshot(&backup, &cfg, &data).unwrap();
        assert_eq!(
            fs::read_to_string(cfg.join("quickshell/LerpLock/Glass.qml")).unwrap(),
            "// stale shadow\n"
        );
        assert_eq!(
            fs::read_to_string(data.join("lerp/qml/Lerp/Core/Old.qml")).unwrap(),
            "// stale core\n"
        );

        let _ = fs::remove_dir_all(&tmp);
    }
}
