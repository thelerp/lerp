#!/usr/bin/env python3
"""Resolve release component commits, input hashes, and nightly artifact reuse."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import time
import tomllib
import urllib.error
import urllib.request

SCHEMA_VERSION = "v1"
SHA_RE = re.compile(r"^[0-9a-f]{40}$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")

RUNTIME_EXT_PINS = (
    ("xdph", "85450448ea40a54ec4f10bd607e68019d8f5cc41"),
    ("cliphist", "v0.7.0"),
    ("awww", "v0.12.1"),
)

ASSETS_EXT_PINS = (
    ("inter", "v4.1:9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e"),
    ("jbm", "v3.3.0:7d171ea3884be22fc08bf1a1aee640a3dc93f031989c27f6f9ceb30a6a668de1"),
    ("macos_like", "a5f16dac25accc3b491b041c4d8bd1dd72141a56"),
)

RUNTIME_LERP_PATHS = (
    "core/CMakeLists.txt",
    "core/common",
    "core/settings",
    "core/files",
    "core/system",
    "core/settings-core",
    "greeter",
    "tools",
    "packaging/builder/Dockerfile.base",
    "packaging/builder/Dockerfile.deps",
    "packaging/builder/common.sh",
    "packaging/builder/build-runtime.sh",
    "packaging/builder/package-runtime.sh",
)

ASSETS_LERP_PATHS = (
    "packaging/builder/package-assets.sh",
    "packaging/builder/common.sh",
)

INSTALLER_LERP_PATHS = (
    "packaging/installer",
    "packaging/manifest.toml",
    "packaging/distros/packages.toml",
    "packaging/templates",
    "compositor/hyprlerp-session",
)

NATIVE_LERP_PATHS = (
    "applications",
    "bin",
    "compositor",
    "config",
    "core",
    "greeter",
    "lib",
    "tools",
    "packaging/arch",
    "packaging/debian",
    "packaging/fedora",
    "packaging/native",
    "packaging/templates",
    "packaging/manifest.toml",
    "packaging/sync.py",
    "packaging/verify-native.sh",
)


def git_rev_parse(repo_dir: str, spec: str) -> str:
    out = subprocess.check_output(
        ["git", "-C", repo_dir, "rev-parse", spec],
        text=True,
    ).strip()
    if not SHA_RE.match(out):
        raise RuntimeError(f"git rev-parse {spec!r} returned non-SHA {out!r}")
    return out


def ls_remote_commit(org_url: str, repo: str, ref: str, *, optional: bool = False) -> str:
    if SHA_RE.match(ref):
        return ref
    url = f"{org_url.rstrip('/')}/{repo}.git"
    patterns = [f"refs/heads/{ref}", f"refs/tags/{ref}^{{}}", f"refs/tags/{ref}", ref]
    attempts = 1 if optional else 3
    last_err: Exception | None = None
    env = {**os.environ, "GIT_TERMINAL_PROMPT": "0"}
    for attempt in range(attempts):
        try:
            out = subprocess.check_output(
                ["git", "ls-remote", url, *patterns],
                text=True,
                stderr=subprocess.DEVNULL if optional else None,
                env=env,
            )
            by_ref: dict[str, str] = {}
            for line in out.splitlines():
                parts = line.split("\t", 1)
                if len(parts) == 2 and SHA_RE.match(parts[0]):
                    by_ref[parts[1]] = parts[0]
            for pat in patterns:
                if pat in by_ref:
                    return by_ref[pat]
            raise RuntimeError(f"ref {ref!r} not found at {url}")
        except Exception as err:
            last_err = err
            if attempt + 1 < attempts:
                time.sleep(2 * (attempt + 1))
    if optional:
        return ""
    raise RuntimeError(f"failed to resolve {repo}@{ref}: {last_err}")


def hash_items(items: list[tuple[str, str]]) -> str:
    h = hashlib.sha256()
    h.update(f"schema={SCHEMA_VERSION}\n".encode("utf-8"))
    for k, v in items:
        h.update(f"{k}={v}\n".encode("utf-8"))
    return h.hexdigest()


def compute_input_hashes(
    lerp_dir: str,
    commits: dict[str, str],
    version: str,
    minisign_pubkey: str,
    app_repos: tuple[str, ...] = (),
) -> dict[str, str]:
    cache: dict[str, str] = {}

    def path_oid(rel: str) -> str:
        if rel not in cache:
            cache[rel] = git_rev_parse(lerp_dir, f"HEAD:{rel}")
        return cache[rel]

    runtime_items: list[tuple[str, str]] = [
        ("hyprlerp", commits["hyprlerp"]),
        ("quicklerp", commits["quicklerp"]),
        ("greetlerp", commits["greetlerp"]),
        ("lerpkit", commits["lerpkit"]),
        ("shell", commits["shell"]),
        *[(app, commits[app]) for app in app_repos if commits.get(app)],
        *RUNTIME_EXT_PINS,
        *[(p, path_oid(p)) for p in RUNTIME_LERP_PATHS],
    ]

    assets_items: list[tuple[str, str]] = [
        ("version", version),
        *ASSETS_EXT_PINS,
        *[(p, path_oid(p)) for p in ASSETS_LERP_PATHS],
    ]

    pubkey_digest = hashlib.sha256(minisign_pubkey.strip().encode("utf-8")).hexdigest()
    installer_items: list[tuple[str, str]] = [
        ("minisign_pubkey_sha256", pubkey_digest),
        *[(p, path_oid(p)) for p in INSTALLER_LERP_PATHS],
    ]

    native_items: list[tuple[str, str]] = [
        ("mac", commits["mac"]),
        ("shell", commits["shell"]),
        ("hyprlerp", commits["hyprlerp"]),
        ("quicklerp", commits["quicklerp"]),
        ("greetlerp", commits["greetlerp"]),
        *[(p, path_oid(p)) for p in NATIVE_LERP_PATHS],
    ]

    return {
        "runtime": hash_items(runtime_items),
        "assets": hash_items(assets_items),
        "installer": hash_items(installer_items),
        "native": hash_items(native_items),
    }


def fetch_text(base_url: str, name: str, timeout: int = 10) -> str | None:
    if base_url.startswith("/") or base_url.startswith("file://"):
        local_dir = base_url[7:] if base_url.startswith("file://") else base_url
        path = os.path.join(local_dir, name)
        try:
            with open(path, encoding="utf-8") as fh:
                return fh.read()
        except OSError:
            return None

    url = f"{base_url.rstrip('/')}/{name}"
    req = urllib.request.Request(url, headers={"User-Agent": "lerp-release-inputs/1"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            if resp.status != 200:
                return None
            return resp.read().decode("utf-8")
    except (urllib.error.URLError, TimeoutError, OSError):
        return None


def parse_sha256sums(text: str | None) -> dict[str, str]:
    sums: dict[str, str] = {}
    if not text:
        return sums
    for raw in text.splitlines():
        line = raw.strip()
        if not line:
            continue
        parts = line.split(None, 1)
        if len(parts) == 2 and SHA256_RE.match(parts[0]):
            sums[parts[1].lstrip("*")] = parts[0]
    return sums


def evaluate_reuse(
    channel: str,
    version: str,
    hashes: dict[str, str],
    nightly_base_url: str,
    force_rebuild: bool,
    reuse_run_id: str,
) -> dict[str, str]:
    result = {
        "reuse_runtime": "false",
        "reused_runtime_sha256": "",
        "reuse_assets": "false",
        "reused_assets_sha256": "",
        "reuse_installer": "false",
        "reused_installer_sha256": "",
        "run_verify_native": "true",
        "prev_native_verified_match": "false",
    }
    if channel != "nightly" or force_rebuild:
        return result

    prev_raw = fetch_text(nightly_base_url, "INPUT_HASHES.json")
    sums_raw = fetch_text(nightly_base_url, "SHA256SUMS")
    if not prev_raw or not sums_raw:
        return result

    try:
        prev = json.loads(prev_raw)
    except json.JSONDecodeError:
        return result
    if not isinstance(prev, dict) or prev.get("schema_version") != 1:
        return result

    sums = parse_sha256sums(sums_raw)
    artifacts = prev.get("artifacts")
    if not isinstance(artifacts, dict):
        artifacts = {}

    if not reuse_run_id:
        expected_names = {
            "runtime": "lerp-runtime-x86_64.tar.zst",
            "assets": f"lerp-assets-{version}.tar.zst",
            "installer": "lerp-up-x86_64-linux-musl",
        }
        for kind, expected_name in expected_names.items():
            if prev.get(f"{kind}_input_hash") != hashes[kind]:
                continue
            art = artifacts.get(kind)
            if not isinstance(art, dict) or art.get("name") != expected_name:
                continue
            sha = art.get("sha256", "")
            if not SHA256_RE.match(sha) or sums.get(expected_name) != sha:
                continue
            result[f"reuse_{kind}"] = "true"
            result[f"reused_{kind}_sha256"] = sha

    if prev.get("native_verified") is True and prev.get("native_input_hash") == hashes["native"]:
        result["prev_native_verified_match"] = "true"
        if not reuse_run_id:
            result["run_verify_native"] = "false"

    return result


def resolve_release(args: argparse.Namespace) -> dict[str, str]:
    in_channel = args.channel.strip()
    in_version = args.version.strip()
    ref_name = os.environ.get("GITHUB_REF_NAME", "").strip()
    ref_full = os.environ.get("GITHUB_REF", "").strip()
    gh_sha = os.environ.get("GITHUB_SHA", "").strip()

    if in_channel == "nightly" or in_version == "nightly":
        channel = "nightly"
        tag = "nightly"
    else:
        channel = "stable"
        tag = in_version or ref_name

    if not tag:
        raise RuntimeError("cannot resolve release tag (neither version input nor GITHUB_REF_NAME set)")

    version = tag[1:] if tag.startswith("v") else tag
    lerp_sha = git_rev_parse(args.lerp_dir, "HEAD")

    manifest_path = os.path.join(args.lerp_dir, "packaging", "manifest.toml")
    with open(manifest_path, "rb") as fh:
        manifest = tomllib.load(fh)
    branches: dict[str, str] = manifest.get("nightly_branches", {})
    shell_repo: str = manifest.get("shell_repo", "shell")
    lerpkit_repo: str = manifest.get("lerpkit_repo", "lerpkit")
    app_repos: tuple[str, ...] = tuple(manifest.get("app_repos", ()))
    optional_apps: set[str] = set(manifest.get("optional_app_repos", ()))

    refs: dict[str, str] = {
        "lerp": gh_sha if SHA_RE.match(gh_sha) else lerp_sha,
        "mac": branches.get("mac", "main"),
        shell_repo: branches.get(shell_repo, "main"),
        "hyprlerp": branches.get("hyprlerp", "main"),
        "quicklerp": branches.get("quicklerp", "main"),
        "greetlerp": branches.get("greetlerp", "main"),
        lerpkit_repo: branches.get(lerpkit_repo, "main"),
    }
    for app in app_repos:
        refs[app] = branches.get(app, "main")

    lock_path = os.path.join(args.lerp_dir, "channels", "stable.lock")
    if channel == "stable" and os.path.isfile(lock_path):
        with open(lock_path, "rb") as fh:
            lock = tomllib.load(fh)
        if lock.get("lerp_release") == tag or not ref_full.startswith("refs/tags/"):
            for name in ("mac", shell_repo, lerpkit_repo, *app_repos):
                c = lock.get("repos", {}).get(name, {}).get("commit", "")
                if SHA_RE.match(c):
                    refs[name] = c
            for name in ("hyprlerp", "quicklerp", "greetlerp"):
                c = lock.get("packages", {}).get(name, {}).get("commit", "")
                if SHA_RE.match(c):
                    refs[name] = c

    org_url = os.environ.get("LERP_ORG_URL", "https://github.com/thelerp")
    commits: dict[str, str] = {"lerp": refs["lerp"]}
    for name in ("mac", shell_repo, "hyprlerp", "quicklerp", "greetlerp", lerpkit_repo):
        commits[name] = ls_remote_commit(org_url, name, refs[name])
    for app in app_repos:
        commits[app] = ls_remote_commit(
            org_url,
            app,
            refs[app],
            optional=app in optional_apps,
        )

    hashes = compute_input_hashes(
        args.lerp_dir,
        commits,
        version,
        os.environ.get("MINISIGN_PUBKEY", ""),
        app_repos=app_repos,
    )

    gh_repo = os.environ.get("GITHUB_REPOSITORY", "thelerp/lerp")
    nightly_base_url = os.environ.get(
        "NIGHTLY_RELEASE_BASE",
        f"https://github.com/{gh_repo}/releases/download/nightly",
    )
    reuse = evaluate_reuse(
        channel=channel,
        version=version,
        hashes=hashes,
        nightly_base_url=nightly_base_url,
        force_rebuild=args.force_rebuild,
        reuse_run_id=args.reuse_run_id.strip(),
    )

    out: dict[str, str] = {
        "channel": channel,
        "tag": tag,
        "version": version,
        "lerp_ref": commits["lerp"],
        "mac_ref": commits["mac"],
        "shell_ref": commits[shell_repo],
        "hyprlerp_ref": commits["hyprlerp"],
        "quicklerp_ref": commits["quicklerp"],
        "greetlerp_ref": commits["greetlerp"],
        "lerpkit_ref": commits[lerpkit_repo],
        **{f"{app.replace('-', '_')}_ref": commits[app] for app in app_repos},
        "runtime_input_hash": hashes["runtime"],
        "assets_input_hash": hashes["assets"],
        "installer_input_hash": hashes["installer"],
        "native_input_hash": hashes["native"],
        **reuse,
    }
    return out


def parse_bool_env(name: str) -> bool:
    return os.environ.get(name, "").strip().lower() in ("1", "true", "yes")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lerp-dir", default=".", help="Path to lerp checkout")
    parser.add_argument("--channel", default=os.environ.get("IN_CHANNEL", ""))
    parser.add_argument("--version", default=os.environ.get("IN_VERSION", ""))
    parser.add_argument("--reuse-run-id", default=os.environ.get("REUSE_RUN_ID", ""))
    parser.add_argument(
        "--force-rebuild",
        action="store_true",
        default=parse_bool_env("FORCE_REBUILD"),
    )
    parser.add_argument("--github-output", default=os.environ.get("GITHUB_OUTPUT", ""))
    args = parser.parse_args()

    out = resolve_release(args)
    rendered = "\n".join(f"{k}={v}" for k, v in out.items()) + "\n"

    if args.github_output:
        with open(args.github_output, "a", encoding="utf-8") as fh:
            fh.write(rendered)
    else:
        sys.stdout.write(rendered)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
