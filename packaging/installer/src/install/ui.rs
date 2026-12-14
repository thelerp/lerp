use super::{InstallPaths, InstallPlan, ReleaseInputs};
use crate::codecs;
use crate::distro::PrivilegeElevator;
use crate::ledger::{ConfigMode, InstallLedger, ReleaseChannel};
use crate::packages::format_gpu_vendors;
use crate::session::gsr_needs_cap_sys_admin;
use std::fs;
use std::io::{self, BufRead, IsTerminal, Write};
use std::path::Path;

pub(super) fn can_prompt_interactive() -> bool {
    io::stdin().is_terminal() || fs::File::open("/dev/tty").is_ok()
}

pub(super) fn confirm_optional(prompt: &str) -> Result<bool, String> {
    print!("{prompt} [y/N] ");
    io::stdout().flush().map_err(|e| e.to_string())?;
    let mut line = String::new();
    if io::stdin().is_terminal() {
        io::stdin()
            .read_line(&mut line)
            .map_err(|e| format!("failed reading confirmation: {e}"))?;
    } else if let Ok(tty) = fs::File::open("/dev/tty") {
        let mut reader = io::BufReader::new(tty);
        reader
            .read_line(&mut line)
            .map_err(|e| format!("failed reading confirmation from /dev/tty: {e}"))?;
    } else {
        return Err(
            "non-interactive stdin (cannot prompt); re-run with --yes to confirm automatically"
                .to_string(),
        );
    }
    let ans = line.trim().to_lowercase();
    Ok(ans == "y" || ans == "yes")
}

pub(super) fn confirm_or_abort(prompt: &str) -> Result<(), String> {
    if confirm_optional(prompt)? {
        Ok(())
    } else {
        Err("aborted by user".to_string())
    }
}

pub(super) fn print_install_plan(plan: &InstallPlan<'_>) {
    println!("Dry-run install plan:");
    println!(
        "  Distro:       {} ({})",
        plan.distro_key, plan.distro_spec.package_manager
    );
    println!("  Version:      {}", plan.version);
    println!("  Channel:      {}", plan.channel);
    println!("  Prefix:       {}", plan.paths.prefix.display());
    println!("  Profile:      {}", plan.opts.profile);
    println!("  Config mode:  {}", plan.opts.config_mode);
    println!("  User-only:    {}", plan.opts.user_only);
    println!(
        "  GPU vendors:  {}",
        format_gpu_vendors(&plan.probe.gpu_vendors)
    );

    if plan.missing_packages.is_empty() {
        println!(
            "  Packages:     none missing (all {} capabilities satisfied)",
            plan.opts.profile
        );
    } else {
        let prefix_elev = match &plan.probe.privilege_elevator {
            PrivilegeElevator::Root => String::new(),
            PrivilegeElevator::Tool(t) => format!("{t} "),
            PrivilegeElevator::None => "<root> ".to_string(),
        };
        if plan.distro_spec.package_manager == "apt" {
            println!("  Command:      {prefix_elev}apt-get update");
        }
        println!(
            "  Command:      {prefix_elev}{} {}",
            plan.distro_spec.install_cmd.join(" "),
            plan.missing_packages.join(" ")
        );
    }

    println!(
        "  Codecs:       {}",
        codecs::plan_summary(plan.distro_key, plan.codec_action)
    );
    let greeter_summary = if plan.opts.user_only || plan.opts.skip_session {
        "skipped (--user-only / --skip-session)"
    } else if plan.opts.greeter {
        "install Lerp login screen (greetd)"
    } else if !plan.opts.yes && can_prompt_interactive() {
        "interactive [y/N] prompt (greetd greeter)"
    } else {
        "skipped (pass --greeter to install)"
    };
    println!("  Greeter:      {greeter_summary}");

    if let Some((rt, sha)) = plan.runtime_input {
        println!(
            "  Runtime:      {} -> {}/releases/{}/runtime (sha256={})",
            rt.display(),
            plan.paths.prefix.display(),
            plan.version,
            sha.as_deref().unwrap_or("computed-on-unpack")
        );
        println!(
            "  Symlink:      {}/current -> releases/{}/runtime",
            plan.paths.prefix.display(),
            plan.version
        );
    }
    if let Some((dt, _)) = plan.desktop_input {
        let cfg_dest = if plan.opts.config_mode == ConfigMode::Isolated {
            plan.paths.config_home.join("lerp/hypr")
        } else {
            plan.paths.config_home.join("hypr")
        };
        println!(
            "  Desktop:      {} -> {}/releases/{}/desktop (hypr cfg -> {})",
            dt.display(),
            plan.paths.prefix.display(),
            plan.version,
            cfg_dest.display()
        );
    }
    if let Some((assets, sha)) = plan.assets_input {
        println!(
            "  Assets:       {} -> {}/releases/{}/assets (sha256={})",
            assets.display(),
            plan.paths.prefix.display(),
            plan.version,
            sha.as_deref().unwrap_or("computed-on-unpack")
        );
    }
    if let Some(ref emoji) = plan.opts.local_apple_emoji {
        println!(
            "  Apple Emoji:  {} -> {}/fonts/apple-emoji/AppleColorEmoji.ttf",
            emoji.display(),
            plan.paths.data_home.display()
        );
    }
    println!(
        "  User portals: {}/dbus-1/services & {}/systemd/user",
        plan.paths.data_home.display(),
        plan.paths.config_home.display()
    );
    if !plan.opts.user_only && !plan.opts.skip_session {
        println!(
            "  PAM file:     {}/lerp-lock (include {})",
            plan.paths.etc_pam_dir.display(),
            plan.distro_spec.pam_auth_include
        );
        if plan.paths.is_usr_read_only() {
            println!("  Session:      SKIPPED (/usr is read-only; immutable OS)");
        } else {
            println!(
                "  Session bin:  {}/hyprlerp-session",
                plan.paths.sys_bin_dir.display()
            );
            println!(
                "  Session file: {}/lerp.desktop",
                plan.paths.sys_sessions_dir.display()
            );
            if let Some(ref gsr_path) = plan.paths.gsr_kms_server_path {
                if gsr_needs_cap_sys_admin(gsr_path) {
                    println!(
                        "  GSR hygiene:  setcap cap_sys_admin+ep {}",
                        gsr_path.display()
                    );
                }
            }
        }
    }
    println!("  Ledger:       {}", plan.paths.ledger_path.display());
}

pub(super) fn print_update_plan(
    old_ledger: &InstallLedger,
    new_version: &str,
    new_channel: ReleaseChannel,
    paths: &InstallPaths,
    reuse_runtime: bool,
    inputs: &ReleaseInputs,
    local_apple_emoji: Option<&Path>,
) {
    println!("Dry-run update plan:");
    println!("  Current version:  {}", old_ledger.version);
    println!("  Target version:   {new_version}");
    println!(
        "  Channel:          {} -> {new_channel}",
        old_ledger.channel
    );
    println!("  Prefix:           {}", paths.prefix.display());
    if reuse_runtime {
        println!(
            "  Runtime layer:    REUSE existing runtime (SHA-256 unchanged, skipping extraction)"
        );
    } else if let Some((ref p, _)) = inputs.runtime {
        println!(
            "  Runtime layer:    extract {} -> {}/releases/{new_version}/runtime",
            p.display(),
            paths.prefix.display()
        );
    } else {
        println!("  Runtime layer:    none");
    }
    if let Some((ref p, _)) = inputs.desktop {
        println!(
            "  Desktop layer:    extract {} -> {}/releases/{new_version}/desktop",
            p.display(),
            paths.prefix.display()
        );
    } else {
        println!("  Desktop layer:    none");
    }
    if let Some((ref p, _)) = inputs.assets {
        println!(
            "  Assets layer:     extract {} -> {}/releases/{new_version}/assets",
            p.display(),
            paths.prefix.display()
        );
    } else {
        println!("  Assets layer:     none");
    }
    if let Some(p) = local_apple_emoji {
        println!(
            "  Apple Emoji:      copy {} -> {}/fonts/apple-emoji/AppleColorEmoji.ttf",
            p.display(),
            paths.data_home.display()
        );
    }
}

pub(super) fn print_rollback_plan(
    ledger: &InstallLedger,
    prev: &str,
    paths: &InstallPaths,
    target_rel: &Path,
) {
    println!("Dry-run rollback plan:");
    println!("  Current version:  {}", ledger.version);
    println!("  Rollback target:  {prev}");
    println!(
        "  Symlink flip:     {}/current -> {}",
        paths.prefix.display(),
        target_rel.display()
    );
    if let Some(ref bdir) = ledger.backup_dir {
        println!("  Restore backup:   {}", bdir.display());
    }
}

pub(super) fn print_uninstall_plan(
    ledger: &InstallLedger,
    paths: &InstallPaths,
    purge_config: bool,
) {
    println!("Dry-run uninstall plan:");
    println!("  Remove symlink:   {}/current", paths.prefix.display());
    println!("  Remove releases:  {}/releases", paths.prefix.display());
    for f in &ledger.installed_files {
        println!("  Remove file:      {}", f.path.display());
    }
    if let Some(ref bdir) = ledger.backup_dir {
        println!("  Restore backup:   {}", bdir.display());
    }
    if purge_config {
        println!(
            "  Purge config:     {}",
            paths.config_home.join("lerp").display()
        );
    }
    for unit in &ledger.disabled_units {
        println!("  Re-enable unit:   {unit}");
    }
    println!("  Packages untouched (never removes user packages)");
}
