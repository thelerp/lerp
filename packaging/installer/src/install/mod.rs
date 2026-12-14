mod greeter;
mod host_pkgs;
mod layers;
mod lifecycle;
#[cfg(test)]
mod tests;
mod ui;

pub use lifecycle::{run_channel_get, run_channel_set, run_rollback, run_uninstall, run_update};

use crate::archive::{verify_sha256, Manifest};
use crate::codecs::{self, CodecAction};
use crate::distro::{detect_vm, is_usr_read_only, probe_system, ProbeReport, SelinuxMode};
use crate::fs_ops::{ensure_prefix_dir, is_regular_non_symlink_file};
use crate::ledger::{
    home_dir, utc_timestamp_iso, validate_version, xdg_config_home, xdg_data_home, xdg_state_home,
    ConfigMode, InstallLedger, ReleaseChannel, DEFAULT_RELEASE_REPO,
};
use crate::packages::{DistroSpec, PackagesCatalog, Profile};
use crate::session::{
    ensure_gsr_kms_cap, install_pam_config, install_session_script, install_wayland_desktop_entry,
    run_restorecon, run_restorecon_paths, GSR_KMS_SERVER_PATH,
};
use greeter::install_bundled_greeter;
use host_pkgs::{compute_missing_packages, install_missing_packages};
use layers::{
    deploy_assets_layer, deploy_desktop_layer, deploy_runtime_layer, install_apple_emoji,
    persist_self_binary, record_installed_file, record_user_portal_files, refresh_fontconfig_cache,
    resolve_release_inputs, seed_vm_shell_defaults,
};
use std::path::PathBuf;
use ui::{can_prompt_interactive, confirm_optional, confirm_or_abort, print_install_plan};

#[derive(Debug, Clone)]
pub struct InstallPaths {
    pub prefix: PathBuf,
    pub ledger_path: PathBuf,
    pub state_dir: PathBuf,
    pub config_home: PathBuf,
    pub data_home: PathBuf,
    pub local_bin_dir: PathBuf,
    pub wallpapers_dir: PathBuf,
    pub etc_pam_dir: PathBuf,
    pub sys_bin_dir: PathBuf,
    pub sys_sessions_dir: PathBuf,
    pub gsr_kms_server_path: Option<PathBuf>,
    pub usr_read_only_override: Option<bool>,
    pub run_fc_cache: bool,
    pub persist_self_binary: bool,
    pub run_systemctl: bool,
}

impl InstallPaths {
    pub fn from_env(prefix: PathBuf) -> Result<Self, String> {
        let home = home_dir()?;
        let state_dir = xdg_state_home()?.join("lerp");
        Ok(Self {
            prefix,
            ledger_path: state_dir.join("ledger.json"),
            state_dir,
            config_home: xdg_config_home()?,
            data_home: xdg_data_home()?,
            local_bin_dir: home.join(".local/bin"),
            wallpapers_dir: home.join("Pictures/Wallpapers"),
            etc_pam_dir: PathBuf::from("/etc/pam.d"),
            sys_bin_dir: PathBuf::from("/usr/local/bin"),
            sys_sessions_dir: PathBuf::from("/usr/share/wayland-sessions"),
            gsr_kms_server_path: Some(PathBuf::from(GSR_KMS_SERVER_PATH)),
            usr_read_only_override: None,
            run_fc_cache: true,
            persist_self_binary: true,
            run_systemctl: true,
        })
    }

    #[cfg(test)]
    pub fn for_test(root: &std::path::Path, prefix: PathBuf) -> Self {
        let state_dir = root.join("state/lerp");
        Self {
            prefix,
            ledger_path: state_dir.join("ledger.json"),
            state_dir,
            config_home: root.join("config"),
            data_home: root.join("data"),
            local_bin_dir: root.join(".local/bin"),
            wallpapers_dir: root.join("Pictures/Wallpapers"),
            etc_pam_dir: root.join("etc/pam.d"),
            sys_bin_dir: root.join("usr/local/bin"),
            sys_sessions_dir: root.join("usr/share/wayland-sessions"),
            gsr_kms_server_path: None,
            usr_read_only_override: Some(false),
            run_fc_cache: false,
            persist_self_binary: false,
            run_systemctl: false,
        }
    }

    pub(super) fn is_usr_read_only(&self) -> bool {
        self.usr_read_only_override.unwrap_or_else(is_usr_read_only)
    }
}

#[derive(Debug, Clone, clap::Args)]
pub struct InstallOptions {
    /// Path to local lerp-runtime tarball (.tar.zst or .tar)
    #[arg(long)]
    pub local_runtime: Option<PathBuf>,

    /// Path to local lerp-desktop tarball (.tar.zst or .tar)
    #[arg(long)]
    pub local_desktop: Option<PathBuf>,

    /// Path to local lerp-assets tarball (.tar.zst or .tar)
    #[arg(long)]
    pub local_assets: Option<PathBuf>,

    /// Path to local AppleColorEmoji.ttf font file
    #[arg(long)]
    pub local_apple_emoji: Option<PathBuf>,

    /// Path or HTTP(S) URL to release manifest JSON
    #[arg(long)]
    pub manifest: Option<String>,

    /// Release channel (stable or nightly)
    #[arg(long, value_enum)]
    pub channel: Option<ReleaseChannel>,

    /// Release version label
    #[arg(long, default_value = "dev")]
    pub version: String,

    /// Installation prefix (defaults to /opt/lerp, or ~/.local/share/lerp with --user-only)
    #[arg(long)]
    pub prefix: Option<PathBuf>,

    /// Install into user directories only without system PAM/session files
    #[arg(long)]
    pub user_only: bool,

    /// Host package profile
    #[arg(long, value_enum, default_value_t = Profile::Core)]
    pub profile: Profile,

    /// Desktop configuration sync mode
    #[arg(long, value_enum, default_value_t = ConfigMode::Isolated)]
    pub config_mode: ConfigMode,

    /// Skip installing missing host packages
    #[arg(long)]
    pub skip_packages: bool,

    /// Skip installing PAM and Wayland session files
    #[arg(long)]
    pub skip_session: bool,

    /// Opt in to third-party hardware H.264/HEVC codecs (Packman on openSUSE, RPM Fusion Free on Fedora)
    #[arg(long)]
    pub codecs: bool,

    /// Install the Lerp login screen (greetd greeter)
    #[arg(long)]
    pub greeter: bool,

    /// Print planned actions without modifying the system
    #[arg(long)]
    pub dry_run: bool,

    /// Allow plaintext http:// URLs for manifest and artifact downloads
    #[arg(long)]
    pub allow_insecure_http: bool,

    /// Require a valid Minisign signature (.minisig) on release-manifest.json
    #[arg(long)]
    pub require_signature: bool,

    /// Override Minisign public key (base64 or 2-line minisign.pub) for manifest verification
    #[arg(long)]
    pub minisign_pubkey: Option<String>,

    /// Assume yes for confirmation prompts
    #[arg(long, short = 'y')]
    pub yes: bool,
}

#[derive(Debug, Clone, clap::Args)]
pub struct UpdateOptions {
    /// Path to local lerp-runtime tarball (.tar.zst or .tar)
    #[arg(long)]
    pub local_runtime: Option<PathBuf>,

    /// Path to local lerp-desktop tarball (.tar.zst or .tar)
    #[arg(long)]
    pub local_desktop: Option<PathBuf>,

    /// Path to local lerp-assets tarball (.tar.zst or .tar)
    #[arg(long)]
    pub local_assets: Option<PathBuf>,

    /// Path to local AppleColorEmoji.ttf font file
    #[arg(long)]
    pub local_apple_emoji: Option<PathBuf>,

    /// Path or HTTP(S) URL to release manifest JSON
    #[arg(long)]
    pub manifest: Option<String>,

    /// Release channel override (stable or nightly)
    #[arg(long, value_enum)]
    pub channel: Option<ReleaseChannel>,

    /// Target release version label
    #[arg(long)]
    pub version: Option<String>,

    /// Print planned actions without modifying the system
    #[arg(long)]
    pub dry_run: bool,

    /// Allow plaintext http:// URLs for manifest and artifact downloads
    #[arg(long)]
    pub allow_insecure_http: bool,

    /// Require a valid Minisign signature (.minisig) on release-manifest.json
    #[arg(long)]
    pub require_signature: bool,

    /// Override Minisign public key (base64 or 2-line minisign.pub) for manifest verification
    #[arg(long)]
    pub minisign_pubkey: Option<String>,

    /// Assume yes for confirmation prompts
    #[arg(long, short = 'y')]
    pub yes: bool,
}

pub(super) type ResolvedArtifact = (PathBuf, Option<String>);

pub(super) struct ReleaseInputs {
    pub(super) manifest: Option<Manifest>,
    pub(super) runtime: Option<ResolvedArtifact>,
    pub(super) desktop: Option<ResolvedArtifact>,
    pub(super) assets: Option<ResolvedArtifact>,
}

pub(super) struct InstallPlan<'a> {
    pub(super) opts: &'a InstallOptions,
    pub(super) paths: &'a InstallPaths,
    pub(super) distro_key: &'a str,
    pub(super) distro_spec: &'a DistroSpec,
    pub(super) probe: &'a ProbeReport,
    pub(super) version: &'a str,
    pub(super) channel: ReleaseChannel,
    pub(super) missing_packages: &'a [String],
    pub(super) codec_action: CodecAction,
    pub(super) runtime_input: Option<&'a ResolvedArtifact>,
    pub(super) desktop_input: Option<&'a ResolvedArtifact>,
    pub(super) assets_input: Option<&'a ResolvedArtifact>,
}

pub fn default_prefix(user_only: bool) -> Result<PathBuf, String> {
    if user_only {
        Ok(xdg_data_home()?.join("lerp"))
    } else {
        Ok(PathBuf::from("/opt/lerp"))
    }
}

pub fn run_install(opts: InstallOptions) -> Result<(), String> {
    let catalog = PackagesCatalog::load_embedded()?;
    let probe = probe_system(&catalog)?;
    let prefix = match opts.prefix.clone() {
        Some(p) => p,
        None => default_prefix(opts.user_only)?,
    };
    let paths = InstallPaths::from_env(prefix)?;
    run_install_with_context(&opts, &paths, &catalog, &probe)
}

pub fn run_install_with_context(
    opts: &InstallOptions,
    paths: &InstallPaths,
    catalog: &PackagesCatalog,
    probe: &ProbeReport,
) -> Result<(), String> {
    let distro_key = probe.distro_key.as_deref().ok_or_else(|| {
        format!(
            "unsupported Linux distribution: id='{}', id_like={:?}",
            probe.os_release.id, probe.os_release.id_like
        )
    })?;
    let distro_spec = catalog
        .distro(distro_key)
        .ok_or_else(|| format!("missing distro spec for {distro_key}"))?;

    let has_local_tarballs =
        opts.local_runtime.is_some() || opts.local_desktop.is_some() || opts.local_assets.is_some();
    let effective_manifest = opts.manifest.clone().or_else(|| {
        if has_local_tarballs {
            None
        } else {
            opts.channel
                .map(|ch| ch.default_manifest_url(DEFAULT_RELEASE_REPO))
        }
    });

    let inputs = resolve_release_inputs(
        effective_manifest.as_deref(),
        opts.local_runtime.as_deref(),
        opts.local_desktop.as_deref(),
        opts.local_assets.as_deref(),
        &paths.state_dir.join("downloads"),
        opts.dry_run,
        opts.allow_insecure_http,
        opts.minisign_pubkey.as_deref(),
        opts.require_signature,
    )?;

    let effective_channel = opts
        .channel
        .or_else(|| inputs.manifest.as_ref().and_then(|m| m.channel))
        .or_else(|| {
            effective_manifest
                .as_deref()
                .and_then(ReleaseChannel::infer_from_manifest_url)
        })
        .unwrap_or_default();

    if let Some(ref emoji_path) = opts.local_apple_emoji {
        if !emoji_path.is_file() {
            return Err(format!(
                "AppleColorEmoji font not found: {}",
                emoji_path.display()
            ));
        }
    }

    validate_version(&opts.version)?;

    let version = if opts.version == "dev" {
        inputs
            .manifest
            .as_ref()
            .and_then(|m| m.version.clone())
            .unwrap_or_else(|| opts.version.clone())
    } else {
        opts.version.clone()
    };
    validate_version(&version)?;

    let missing_packages = if opts.skip_packages {
        Vec::new()
    } else {
        compute_missing_packages(probe, catalog, distro_key, distro_spec, opts.profile)
    };
    let codec_action = if opts.skip_packages {
        CodecAction::NotNeeded
    } else {
        codecs::decide_action(distro_key, opts.codecs, opts.yes, can_prompt_interactive())
    };

    if opts.dry_run {
        print_install_plan(&InstallPlan {
            opts,
            paths,
            distro_key,
            distro_spec,
            probe,
            version: &version,
            channel: effective_channel,
            missing_packages: &missing_packages,
            codec_action,
            runtime_input: inputs.runtime.as_ref(),
            desktop_input: inputs.desktop.as_ref(),
            assets_input: inputs.assets.as_ref(),
        });
        return Ok(());
    }

    if probe.immutable.is_immutable && !missing_packages.is_empty() {
        let pkg_list = missing_packages.join(" ");
        let guide = if probe.immutable.ostree_booted || distro_key == "fedora" {
            format!("rpm-ostree install {pkg_list}")
        } else if distro_key == "opensuse" {
            format!("sudo transactional-update pkg install {pkg_list}")
        } else {
            format!("install the missing packages with your immutable OS tool: {pkg_list}")
        };
        return Err(format!(
            "immutable OS detected ({}): `{}` cannot install host packages directly.\n  1. Layer missing host packages first:\n       {guide}\n  2. Reboot, then re-run:\n       lerp-up install --skip-packages --user-only",
            probe.immutable.reasons.join(", "),
            distro_spec.package_manager
        ));
    }

    if !missing_packages.is_empty() && !opts.yes {
        confirm_or_abort(&format!(
            "Install {} missing host package(s) via {}? ({})",
            missing_packages.len(),
            distro_spec.package_manager,
            missing_packages.join(" ")
        ))?;
    }

    let installed_packages = install_missing_packages(
        distro_key,
        distro_spec,
        probe,
        &missing_packages,
        &paths.state_dir.join("downloads"),
    )?;

    let mut show_codec_followup = false;
    match codec_action {
        CodecAction::NotNeeded => {}
        CodecAction::Enable => codecs::enable_distro_codecs(distro_key, probe)?,
        CodecAction::PromptInteractive => {
            if let Some(prompt) = codecs::interactive_prompt(distro_key) {
                if confirm_optional(prompt)? {
                    codecs::enable_distro_codecs(distro_key, probe)?;
                } else {
                    show_codec_followup = true;
                }
            }
        }
        CodecAction::SkipWithHint => show_codec_followup = true,
    }

    let previous_version = InstallLedger::load(&paths.ledger_path)
        .ok()
        .map(|old| old.version)
        .filter(|prev| prev != &version);

    let mut ledger = InstallLedger {
        version: version.clone(),
        previous_version,
        prefix: paths.prefix.clone(),
        config_mode: opts.config_mode,
        profile: opts.profile,
        user_only: opts.user_only,
        distro: distro_key.to_string(),
        installed_packages,
        installed_files: Vec::new(),
        backup_dir: None,
        disabled_units: Vec::new(),
        runtime_sha256: None,
        desktop_sha256: None,
        assets_sha256: None,
        greeter_installed: false,
        channel: effective_channel,
        manifest_url: effective_manifest,
        updated_at: utc_timestamp_iso(),
    };

    let save_checkpoint = |ledger: &mut InstallLedger| -> Result<(), String> {
        ledger.updated_at = utc_timestamp_iso();
        ledger.save_atomic(&paths.ledger_path)
    };

    let mut elevated_prefix_opt: Option<bool> = None;
    let mut need_prefix = || -> Result<bool, String> {
        if let Some(elev) = elevated_prefix_opt {
            return Ok(elev);
        }
        let elev = ensure_prefix_dir(&paths.prefix, opts.user_only, &probe.privilege_elevator)?;
        elevated_prefix_opt = Some(elev);
        Ok(elev)
    };

    if let Some((rt_path, expected_sha)) = inputs.runtime {
        let actual_sha = verify_sha256(&rt_path, expected_sha.as_deref())?;
        let elevated_prefix = need_prefix()?;
        deploy_runtime_layer(
            &rt_path,
            paths,
            &version,
            elevated_prefix,
            &probe.privilege_elevator,
            &mut ledger.installed_files,
        )?;
        ledger.runtime_sha256 = Some(actual_sha);
        save_checkpoint(&mut ledger)?;
    }

    if let Some((dt_path, expected_sha)) = inputs.desktop {
        let actual_sha = verify_sha256(&dt_path, expected_sha.as_deref())?;
        let elevated_prefix = need_prefix()?;
        ledger.backup_dir = deploy_desktop_layer(
            &dt_path,
            paths,
            &version,
            opts.config_mode,
            elevated_prefix,
            &probe.privilege_elevator,
            &mut ledger.installed_files,
        )?;
        ledger.desktop_sha256 = Some(actual_sha);
        save_checkpoint(&mut ledger)?;
    }

    let mut fonts_updated = false;
    if let Some((assets_path, expected_sha)) = inputs.assets {
        let actual_sha = verify_sha256(&assets_path, expected_sha.as_deref())?;
        let elevated_prefix = need_prefix()?;
        deploy_assets_layer(
            &assets_path,
            paths,
            &version,
            elevated_prefix,
            &probe.privilege_elevator,
            &mut ledger.installed_files,
        )?;
        ledger.assets_sha256 = Some(actual_sha);
        fonts_updated = true;
        save_checkpoint(&mut ledger)?;
    }

    if let Some(ref emoji_path) = opts.local_apple_emoji {
        install_apple_emoji(emoji_path, &paths.data_home, &mut ledger.installed_files)?;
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

    record_user_portal_files(paths, &mut ledger.installed_files)?;
    if paths.persist_self_binary {
        persist_self_binary(
            paths,
            opts.user_only,
            &probe.privilege_elevator,
            &mut ledger.installed_files,
        )?;
    }
    save_checkpoint(&mut ledger)?;

    if !opts.user_only && !opts.skip_session {
        let mut system_files = Vec::new();
        let pam_file = install_pam_config(
            &paths.etc_pam_dir,
            &distro_spec.pam_auth_include,
            &probe.privilege_elevator,
        )?;
        system_files.push(pam_file);

        if paths.is_usr_read_only() {
            eprintln!(
                "Warning: /usr is read-only (immutable OS). Skipping /usr/local/bin/hyprlerp-session and /usr/share/wayland-sessions/lerp.desktop."
            );
            eprintln!(
                "Guidance: re-run with --user-only or configure your display manager / ~/.local/bin/hyprlerp-session manually."
            );
        } else {
            let session_script = install_session_script(
                &paths.sys_bin_dir,
                &paths.prefix,
                opts.config_mode,
                &probe.privilege_elevator,
            )?;
            system_files.push(session_script);

            let desktop_entry = install_wayland_desktop_entry(
                &paths.sys_sessions_dir,
                &paths.sys_bin_dir.join("hyprlerp-session"),
                &probe.privilege_elevator,
            )?;
            system_files.push(desktop_entry);

            if matches!(
                probe.selinux,
                SelinuxMode::Enforcing | SelinuxMode::Permissive
            ) {
                run_restorecon(&system_files, &probe.privilege_elevator);
                run_restorecon_paths(
                    &[paths.prefix.clone(), paths.sys_bin_dir.join("lerp-up")],
                    &probe.privilege_elevator,
                );
            }

            if let Some(ref gsr_path) = paths.gsr_kms_server_path {
                if let Err(e) = ensure_gsr_kms_cap(gsr_path, &probe.privilege_elevator) {
                    eprintln!(
                        "Warning: could not set cap_sys_admin+ep on {} ({e}); Lerp will use wf-recorder without root prompts.",
                        gsr_path.display()
                    );
                }
            }
        }

        for f in system_files {
            record_installed_file(&mut ledger.installed_files, f);
        }
        save_checkpoint(&mut ledger)?;
    }

    let mut show_greeter_followup = false;
    let greeter_script = paths
        .prefix
        .join("releases")
        .join(&version)
        .join("desktop/share/lerp/greeter/scripts/install.sh");
    let greeter_theme = paths
        .prefix
        .join("releases")
        .join(&version)
        .join("desktop/config/quickshell/LerpGreeter");
    if !opts.user_only
        && !opts.skip_session
        && !paths.is_usr_read_only()
        && is_regular_non_symlink_file(&greeter_script)?
    {
        let want_greeter = if opts.greeter {
            true
        } else if !opts.yes && can_prompt_interactive() {
            confirm_optional("Install Lerp login screen (greetd greeter)?")?
        } else {
            show_greeter_followup = true;
            false
        };
        if want_greeter {
            install_bundled_greeter(
                &paths.prefix,
                &paths.sys_bin_dir,
                &greeter_script,
                &greeter_theme,
                distro_spec,
                opts.skip_packages,
                &probe.privilege_elevator,
                &mut ledger.installed_packages,
            )?;
            if matches!(
                probe.selinux,
                SelinuxMode::Enforcing | SelinuxMode::Permissive
            ) {
                run_restorecon_paths(
                    &[
                        PathBuf::from("/usr/share/lerp-greeter"),
                        PathBuf::from("/etc/greetd"),
                        PathBuf::from("/var/lib/lerp-greeter"),
                        PathBuf::from("/var/cache/lerp-greeter"),
                        paths.sys_bin_dir.join("lerp-greeter-session"),
                        paths.sys_bin_dir.join("lerp-greeter-run"),
                        paths.sys_bin_dir.join("lerp-greeter-sync"),
                    ],
                    &probe.privilege_elevator,
                );
            }
            ledger.greeter_installed = true;
            save_checkpoint(&mut ledger)?;
        }
    }

    let greeter_installed = ledger.greeter_installed;

    println!(
        "Lerp {} installed at {}",
        ledger.version,
        paths.prefix.display()
    );
    if show_codec_followup {
        if let Some(note) = codecs::followup_note(distro_key) {
            println!("{note}");
        }
    }
    if show_greeter_followup {
        println!("Tip: pass --greeter to also install the Lerp login screen (greetd).");
    }
    if greeter_installed {
        if let Some(ref dm) = probe.display_manager {
            let greeter_unit = greeter::greeter_systemd_unit(&paths.prefix);
            if let Some(notice) = greeter::format_greeter_dm_notice(dm, greeter_unit) {
                println!("{notice}");
            }
        }
    }
    Ok(())
}
