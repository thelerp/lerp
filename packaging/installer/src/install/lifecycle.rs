use super::greeter::{bundled_greetd_path, uninstall_bundled_greeter, update_bundled_greeter};
use super::layers::{
    deploy_assets_layer, deploy_desktop_layer, deploy_runtime_layer, install_apple_emoji,
    persist_self_binary, prune_symlinks_in_dir, record_user_portal_files, refresh_fontconfig_cache,
    resolve_release_inputs, seed_vm_shell_defaults, sync_and_record_desktop_configs,
    wire_desktop_links, wire_runtime_links,
};
use super::ui::{confirm_or_abort, print_rollback_plan, print_uninstall_plan, print_update_plan};
use super::{InstallPaths, UpdateOptions};
use crate::archive::verify_sha256;
use crate::config_sync::restore_backup_snapshot;
use crate::distro::{detect_privilege_elevator, detect_vm, PrivilegeElevator};
use crate::fs_ops::{
    atomic_symlink_with_elevation, ensure_prefix_dir, prefix_needs_elevation,
    remove_dir_with_elevation, remove_path_with_elevation, run_elevated_cmd,
};
use crate::ledger::{
    sha256_file, utc_timestamp_iso, validate_version, InstallLedger, ReleaseChannel,
    DEFAULT_RELEASE_REPO,
};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

pub(super) fn flip_current_symlink_with_elevation(
    prefix: &Path,
    target: &Path,
    elevated_prefix: bool,
    elevator: &PrivilegeElevator,
) -> Result<(), String> {
    atomic_symlink_with_elevation(target, &prefix.join("current"), elevated_prefix, elevator)
}

pub(super) fn resolve_active_runtime_dir(prefix: &Path, current_ver: &str) -> Option<PathBuf> {
    let current = prefix.join("current");
    if let Ok(resolved) = fs::canonicalize(&current) {
        if resolved.join("bin").is_dir() {
            return Some(resolved);
        }
    }
    let ver_rt = prefix.join("releases").join(current_ver).join("runtime");
    if ver_rt.join("bin").is_dir() {
        return Some(ver_rt);
    }
    None
}

fn restore_ledger_backup(ledger: &InstallLedger, paths: &InstallPaths) -> Result<(), String> {
    if let Some(ref bdir) = ledger.backup_dir {
        if bdir.is_dir() {
            restore_backup_snapshot(bdir, &paths.config_home, &paths.data_home)?;
        }
    }
    Ok(())
}

pub fn run_channel_get() -> Result<ReleaseChannel, String> {
    let ledger_path = InstallLedger::default_path()?;
    run_channel_get_at(&ledger_path)
}

pub fn run_channel_get_at(ledger_path: &Path) -> Result<ReleaseChannel, String> {
    let ledger = InstallLedger::load(ledger_path).map_err(|_| {
        format!(
            "no existing installation ledger found at {} (run `lerp-up install` first)",
            ledger_path.display()
        )
    })?;
    Ok(ledger.channel)
}

pub fn run_channel_set(channel: ReleaseChannel) -> Result<InstallLedger, String> {
    let ledger_path = InstallLedger::default_path()?;
    run_channel_set_at(&ledger_path, channel)
}

pub fn run_channel_set_at(
    ledger_path: &Path,
    channel: ReleaseChannel,
) -> Result<InstallLedger, String> {
    let mut ledger = InstallLedger::load(ledger_path).map_err(|_| {
        format!(
            "no existing installation ledger found at {} (run `lerp-up install` first)",
            ledger_path.display()
        )
    })?;
    ledger.channel = channel;
    if let Some(new_url) =
        channel.rewrite_manifest_url(ledger.manifest_url.as_deref(), DEFAULT_RELEASE_REPO)
    {
        ledger.manifest_url = Some(new_url);
    }
    ledger.updated_at = utc_timestamp_iso();
    ledger.save_atomic(ledger_path)?;
    Ok(ledger)
}

pub fn run_update(opts: UpdateOptions) -> Result<(), String> {
    let ledger_path = InstallLedger::default_path()?;
    let ledger = InstallLedger::load(&ledger_path).map_err(|_| {
        format!(
            "no existing installation ledger found at {} (run `lerp-up install` first)",
            ledger_path.display()
        )
    })?;
    let paths = InstallPaths::from_env(ledger.prefix.clone())?;
    let elevator = detect_privilege_elevator();
    run_update_with_context(&opts, &paths, &elevator)
}

pub fn run_update_with_context(
    opts: &UpdateOptions,
    paths: &InstallPaths,
    elevator: &PrivilegeElevator,
) -> Result<(), String> {
    let old_ledger = InstallLedger::load(&paths.ledger_path)?;
    let has_local_input =
        opts.local_runtime.is_some() || opts.local_desktop.is_some() || opts.local_assets.is_some();
    let target_channel = opts.channel.unwrap_or(old_ledger.channel);
    let resolved_manifest = if let Some(ref m) = opts.manifest {
        Some(m.clone())
    } else if has_local_input {
        None
    } else if opts.channel.is_some() && opts.channel != Some(old_ledger.channel) {
        target_channel
            .rewrite_manifest_url(old_ledger.manifest_url.as_deref(), DEFAULT_RELEASE_REPO)
            .or_else(|| Some(target_channel.default_manifest_url(DEFAULT_RELEASE_REPO)))
    } else {
        old_ledger.manifest_url.clone()
    };
    let effective_manifest = resolved_manifest.as_deref();
    if effective_manifest.is_none() && !has_local_input && opts.local_apple_emoji.is_none() {
        return Err(
            "no update source specified and no manifest_url recorded in ledger.json; pass --manifest <url> or --local-runtime/--local-desktop"
                .to_string(),
        );
    }
    let inputs = resolve_release_inputs(
        effective_manifest,
        opts.local_runtime.as_deref(),
        opts.local_desktop.as_deref(),
        opts.local_assets.as_deref(),
        &paths.state_dir.join("downloads"),
        opts.dry_run,
        opts.allow_insecure_http,
        opts.minisign_pubkey.as_deref(),
        opts.require_signature,
    )?;

    if let Some(ref emoji_path) = opts.local_apple_emoji {
        if !emoji_path.is_file() {
            return Err(format!(
                "AppleColorEmoji font not found: {}",
                emoji_path.display()
            ));
        }
    }

    if let Some(ref v) = opts.version {
        validate_version(v)?;
    }
    let new_version = opts
        .version
        .clone()
        .or_else(|| inputs.manifest.as_ref().and_then(|m| m.version.clone()))
        .unwrap_or_else(|| format!("{}-next", old_ledger.version));
    validate_version(&new_version)?;

    let existing_runtime_dir = resolve_active_runtime_dir(&paths.prefix, &old_ledger.version);
    let mut reuse_runtime = false;
    let mut new_runtime_sha = old_ledger.runtime_sha256.clone();

    if let Some((ref rt_path, ref expected_sha)) = inputs.runtime {
        let candidate_sha = if opts.dry_run {
            if let Some(exp) = expected_sha {
                Some(exp.clone())
            } else if rt_path.is_file() {
                Some(sha256_file(rt_path)?)
            } else {
                None
            }
        } else {
            Some(verify_sha256(rt_path, expected_sha.as_deref())?)
        };
        if let Some(sha) = candidate_sha {
            if old_ledger.runtime_sha256.as_deref() == Some(sha.as_str())
                && existing_runtime_dir.is_some()
            {
                reuse_runtime = true;
            }
            new_runtime_sha = Some(sha);
        }
    } else if existing_runtime_dir.is_some() {
        reuse_runtime = true;
    }

    let new_channel = opts
        .channel
        .or_else(|| inputs.manifest.as_ref().and_then(|m| m.channel))
        .unwrap_or(target_channel);

    if opts.dry_run {
        print_update_plan(
            &old_ledger,
            &new_version,
            new_channel,
            paths,
            reuse_runtime,
            &inputs,
            opts.local_apple_emoji.as_deref(),
        );
        return Ok(());
    }

    if !opts.yes {
        confirm_or_abort(&format!(
            "Update Lerp from {} to {}?",
            old_ledger.version, new_version
        ))?;
    }

    let elevated_prefix = ensure_prefix_dir(&paths.prefix, old_ledger.user_only, elevator)?;

    let mut installed_files = old_ledger.installed_files;
    let mut runtime_active = false;

    if reuse_runtime {
        if let Some(src_rt) = existing_runtime_dir {
            let rel_rt = PathBuf::from("releases").join(&new_version).join("runtime");
            let new_rt_link = paths.prefix.join(&rel_rt);
            let same_target = new_rt_link == src_rt
                || fs::canonicalize(&new_rt_link)
                    .ok()
                    .zip(fs::canonicalize(&src_rt).ok())
                    .is_some_and(|(a, b)| a == b);
            if !same_target {
                if fs::symlink_metadata(&new_rt_link)
                    .is_ok_and(|m| !m.file_type().is_symlink() && m.is_dir())
                {
                    remove_dir_with_elevation(&new_rt_link, elevator)?;
                }
                atomic_symlink_with_elevation(&src_rt, &new_rt_link, elevated_prefix, elevator)?;
            }
            flip_current_symlink_with_elevation(&paths.prefix, &rel_rt, elevated_prefix, elevator)?;
            runtime_active = true;
            println!("Reused existing runtime (SHA-256 match); skipped extraction.");
        }
    } else if let Some((rt_path, _)) = inputs.runtime {
        deploy_runtime_layer(&rt_path, paths, &new_version, elevated_prefix, elevator)?;
        runtime_active = true;
    }

    let mut new_desktop_sha = old_ledger.desktop_sha256.clone();
    let backup_dir_used = old_ledger.backup_dir.clone();

    if let Some((dt_path, expected_sha)) = inputs.desktop {
        let actual_sha = verify_sha256(&dt_path, expected_sha.as_deref())?;
        let _ = deploy_desktop_layer(
            &dt_path,
            paths,
            &new_version,
            old_ledger.config_mode,
            elevated_prefix,
            elevator,
            &mut installed_files,
        )?;
        new_desktop_sha = Some(actual_sha);
    }

    if runtime_active {
        wire_runtime_links(paths, elevated_prefix, elevator, &mut installed_files)?;
    }

    let mut new_assets_sha = old_ledger.assets_sha256.clone();
    let mut fonts_updated = false;
    if let Some((assets_path, expected_sha)) = inputs.assets {
        let actual_sha = verify_sha256(&assets_path, expected_sha.as_deref())?;
        deploy_assets_layer(
            &assets_path,
            paths,
            &new_version,
            elevated_prefix,
            elevator,
            &mut installed_files,
        )?;
        new_assets_sha = Some(actual_sha);
        fonts_updated = true;
    }

    if let Some(ref emoji_path) = opts.local_apple_emoji {
        install_apple_emoji(emoji_path, &paths.data_home, &mut installed_files)?;
        fonts_updated = true;
    }

    if fonts_updated {
        refresh_fontconfig_cache(paths.run_fc_cache);
    }

    if let Some(vm_name) = detect_vm() {
        if seed_vm_shell_defaults(&paths.config_home)? {
            println!(
                "Detected virtual machine ({vm_name}): applied lite visual defaults (switch anytime in Lerp Settings)."
            );
        }
    }

    if old_ledger.greeter_installed && !old_ledger.user_only && !paths.is_usr_read_only() {
        update_bundled_greeter(paths, &new_version, Some(&old_ledger.version), elevator);
    }

    record_user_portal_files(paths, &mut installed_files)?;
    if paths.persist_self_binary {
        persist_self_binary(paths, old_ledger.user_only, elevator, &mut installed_files)?;
    }

    let manifest_url = effective_manifest
        .map(str::to_string)
        .or(old_ledger.manifest_url);

    let previous_version = if new_version != old_ledger.version {
        Some(old_ledger.version.clone())
    } else {
        old_ledger.previous_version.clone()
    };

    let updated = InstallLedger {
        version: new_version.clone(),
        previous_version,
        prefix: paths.prefix.clone(),
        config_mode: old_ledger.config_mode,
        profile: old_ledger.profile,
        user_only: old_ledger.user_only,
        distro: old_ledger.distro,
        installed_packages: old_ledger.installed_packages,
        installed_files,
        backup_dir: backup_dir_used,
        disabled_units: old_ledger.disabled_units,
        runtime_sha256: new_runtime_sha,
        desktop_sha256: new_desktop_sha,
        assets_sha256: new_assets_sha,
        greeter_installed: old_ledger.greeter_installed,
        channel: new_channel,
        manifest_url,
        updated_at: utc_timestamp_iso(),
    };
    updated.save_atomic(&paths.ledger_path)?;
    println!("Updated Lerp {} -> {}", old_ledger.version, new_version);
    Ok(())
}

pub fn run_rollback(dry_run: bool, yes: bool) -> Result<(), String> {
    let ledger_path = InstallLedger::default_path()?;
    let ledger = InstallLedger::load(&ledger_path)?;
    let paths = InstallPaths::from_env(ledger.prefix.clone())?;
    let elevator = detect_privilege_elevator();
    run_rollback_with_elevator(&paths, dry_run, yes, &elevator)
}

#[cfg(test)]
pub fn run_rollback_with_context(
    paths: &InstallPaths,
    dry_run: bool,
    yes: bool,
) -> Result<(), String> {
    run_rollback_with_elevator(paths, dry_run, yes, &PrivilegeElevator::Root)
}

pub fn run_rollback_with_elevator(
    paths: &InstallPaths,
    dry_run: bool,
    yes: bool,
    elevator: &PrivilegeElevator,
) -> Result<(), String> {
    let ledger = InstallLedger::load(&paths.ledger_path)?;
    let prev = ledger.previous_version.as_deref().ok_or_else(|| {
        "no previous_version recorded in ledger.json; cannot rollback".to_string()
    })?;
    validate_version(prev)?;

    let prev_runtime = paths.prefix.join("releases").join(prev).join("runtime");
    let prev_release = paths.prefix.join("releases").join(prev);
    let target_rel = if prev_runtime.exists() {
        PathBuf::from("releases").join(prev).join("runtime")
    } else if prev_release.exists() {
        PathBuf::from("releases").join(prev)
    } else {
        return Err(format!(
            "previous release directory does not exist at {}",
            prev_release.display()
        ));
    };

    if dry_run {
        print_rollback_plan(&ledger, prev, paths, &target_rel);
        return Ok(());
    }

    if !yes {
        confirm_or_abort(&format!(
            "Rollback Lerp from {} to {}?",
            ledger.version, prev
        ))?;
    }

    let elevated_prefix = prefix_needs_elevation(&paths.prefix, ledger.user_only, elevator);
    flip_current_symlink_with_elevation(&paths.prefix, &target_rel, elevated_prefix, elevator)?;

    let prev_desktop = prev_release.join("desktop");
    if !prev_desktop.is_dir() {
        restore_ledger_backup(&ledger, paths)?;
    }

    let mut installed_files = ledger.installed_files;
    if prev_desktop.is_dir() {
        sync_and_record_desktop_configs(
            &prev_desktop,
            paths,
            ledger.config_mode,
            "rollback-",
            &mut installed_files,
        )?;
        wire_desktop_links(&prev_desktop, paths, &mut installed_files)?;
    }
    wire_runtime_links(paths, elevated_prefix, elevator, &mut installed_files)?;
    if ledger.greeter_installed && !ledger.user_only && !paths.is_usr_read_only() {
        update_bundled_greeter(paths, prev, Some(&ledger.version), elevator);
    }

    let rolled = InstallLedger {
        version: prev.to_string(),
        previous_version: None,
        installed_files,
        updated_at: utc_timestamp_iso(),
        ..ledger
    };
    rolled.save_atomic(&paths.ledger_path)?;
    println!("Rolled back Lerp to {prev}");
    Ok(())
}

pub fn run_uninstall(purge_config: bool, dry_run: bool, yes: bool) -> Result<(), String> {
    let ledger_path = InstallLedger::default_path()?;
    let ledger = InstallLedger::load(&ledger_path)?;
    let paths = InstallPaths::from_env(ledger.prefix.clone())?;
    let elevator = detect_privilege_elevator();
    run_uninstall_with_context(&paths, purge_config, dry_run, yes, &elevator)
}

pub fn run_uninstall_with_context(
    paths: &InstallPaths,
    purge_config: bool,
    dry_run: bool,
    yes: bool,
    elevator: &PrivilegeElevator,
) -> Result<(), String> {
    let ledger = InstallLedger::load(&paths.ledger_path)?;

    if dry_run {
        print_uninstall_plan(&ledger, paths, purge_config);
        return Ok(());
    }

    if !yes {
        confirm_or_abort(&format!(
            "Uninstall Lerp {} from {}?",
            ledger.version,
            paths.prefix.display()
        ))?;
    }

    // Remove `current` before invoking greeter uninstall so bundled agreety under
    // `<prefix>/current/bin/agreety` is already gone when fallback checks run.
    let current = paths.prefix.join("current");
    let had_bundled_greetd = bundled_greetd_path(&paths.prefix).is_some();
    if fs::symlink_metadata(&current).is_ok() {
        remove_path_with_elevation(&current, elevator)?;
    }
    let share_link = paths.prefix.join("share");
    if fs::symlink_metadata(&share_link).is_ok_and(|m| m.file_type().is_symlink()) {
        remove_path_with_elevation(&share_link, elevator)?;
    }
    if ledger.greeter_installed {
        uninstall_bundled_greeter(
            paths,
            &ledger.version,
            ledger.previous_version.as_deref(),
            had_bundled_greetd,
            elevator,
        );
    }
    let releases = paths.prefix.join("releases");
    if releases.exists() {
        remove_dir_with_elevation(&releases, elevator)?;
    }
    if paths.prefix.is_dir()
        && fs::read_dir(&paths.prefix)
            .map(|mut it| it.next().is_none())
            .unwrap_or(false)
    {
        if let Err(e) = fs::remove_dir(&paths.prefix) {
            if e.kind() == std::io::ErrorKind::PermissionDenied {
                let p = paths.prefix.to_string_lossy();
                let _ = run_elevated_cmd(elevator, "rmdir", &["--", &p]);
            }
        }
    }

    for f in &ledger.installed_files {
        if let Some(recorded_target) = f.sha256.strip_prefix("symlink:") {
            if is_owned_installed_symlink(&f.path, recorded_target, &paths.prefix) {
                remove_path_with_elevation(&f.path, elevator)?;
            }
        } else if fs::symlink_metadata(&f.path).is_ok() {
            remove_path_with_elevation(&f.path, elevator)?;
        }
    }
    for dir in [
        paths.local_bin_dir.clone(),
        paths.config_home.join("systemd/user"),
        paths.data_home.join("applications"),
    ] {
        prune_symlinks_in_dir(&dir, |_, target| target.starts_with(&paths.prefix), None);
    }

    restore_ledger_backup(&ledger, paths)?;

    if purge_config {
        let lerp_cfg = paths.config_home.join("lerp");
        if lerp_cfg.exists() {
            fs::remove_dir_all(&lerp_cfg)
                .map_err(|e| format!("failed to purge {}: {e}", lerp_cfg.display()))?;
        }
    }

    if paths.run_systemctl {
        cleanup_user_systemd_units("systemctl");
    }

    for unit in &ledger.disabled_units {
        let _ = Command::new("systemctl")
            .args(["--user", "enable", "--now", unit])
            .status();
    }

    if paths.ledger_path.exists() {
        fs::remove_file(&paths.ledger_path).map_err(|e| {
            format!(
                "failed to remove ledger {}: {e}",
                paths.ledger_path.display()
            )
        })?;
    }

    println!(
        "Uninstalled Lerp {} (host packages untouched).",
        ledger.version
    );
    Ok(())
}

fn is_owned_installed_symlink(path: &Path, recorded_target: &str, prefix: &Path) -> bool {
    match fs::read_link(path) {
        Ok(actual) => actual == Path::new(recorded_target) || actual.starts_with(prefix),
        Err(_) => false,
    }
}

pub(super) fn cleanup_user_systemd_units(systemctl_bin: &str) {
    let _ = Command::new(systemctl_bin)
        .args(["--user", "stop", "lerp-portal-globalshortcuts.service"])
        .output();
    let _ = Command::new(systemctl_bin)
        .args(["--user", "stop", "lerpkit-pool.service"])
        .output();
    let _ = Command::new(systemctl_bin)
        .args(["--user", "daemon-reload"])
        .output();
}
