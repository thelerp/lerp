#!/usr/bin/env python3
"""Render generated native packaging specs and sync mirrored AUR/Debian files.

Single source of truth:
  - channels/stable.lock
  - packaging/manifest.toml
  - packaging/templates/{portals,session}/*
  - packaging/arch/PKGBUILD.in
  - packaging/fedora/lerp.spec.in
  - compositor/hyprlerp-session, bin/lerp-user-setup, THIRD_PARTY_NOTICES.md
"""
from __future__ import annotations

import argparse
import difflib
import os
import pathlib
import sys
import tomllib


def read_text(path: pathlib.Path) -> str:
    return path.read_text(encoding="utf-8")


def substitute(template: str, mapping: dict[str, str]) -> str:
    out = template
    for key, val in mapping.items():
        out = out.replace(f"@{key}@", val)
    return out


def load_pins(lock_path: pathlib.Path) -> tuple[str, dict[str, str]]:
    with lock_path.open("rb") as f:
        lock = tomllib.load(f)
    rel = str(lock.get("lerp_release", "0.1.0")).lstrip("v")
    pins: dict[str, str] = {}
    for section in ("repos", "packages"):
        for name, entry in (lock.get(section) or {}).items():
            pins[name] = entry["commit"]
    return rel, pins


def render_session_templates(root: pathlib.Path) -> dict[str, str]:
    tdir = root / "packaging" / "templates" / "session"
    greetlerp_install = read_text(tdir / "greetlerp.install")
    desktop_tmpl = read_text(tdir / "lerp.desktop.in")
    pam_tmpl = read_text(tdir / "lerp-lock.pam.in")
    return {
        "greetlerp_install": greetlerp_install,
        "desktop_native": substitute(
            desktop_tmpl,
            {
                "COMMENT": "Lerp desktop session (hyprlerp)",
                "EXEC": "/usr/bin/hyprlerp-session",
                "TRY_EXEC_LINE": "",
            },
        ).rstrip("\n"),
        "pam_aur_system_auth": substitute(
            pam_tmpl, {"MANAGER": "lerp-bin", "PAM_INCLUDE": "system-auth"}
        ),
    }


def shipped_lerp_bins(root: pathlib.Path) -> list[str]:
    return sorted(
        {p.name for p in (root / "bin").iterdir() if p.is_file()} | {"hyprlerp-session"}
    )


def render_debian_lerp_install(root: pathlib.Path) -> str:
    lines = [f"usr/bin/{name}" for name in shipped_lerp_bins(root)]
    lines += [
        "usr/share/lerp/lib",
        "usr/share/lerp/themes",
        "usr/share/lerp/wallpapers",
        "usr/share/lerp/defaults/config/hypr",
        "usr/share/lerp/defaults/config/hypr-lerp",
        "usr/share/lerp/defaults/share",
        "usr/share/lerp/.version",
        "usr/share/applications/org.lerp.Settings.desktop",
        "usr/share/wayland-sessions/lerp.desktop",
        "etc/pam.d/lerp-lock",
    ]
    return "\n".join(lines) + "\n"


def render_arch_pkgbuild(
    root: pathlib.Path,
    manifest: dict,
    rel: str,
    pins: dict[str, str],
    channel: str,
) -> str:
    repos: list[str] = manifest["repos"]
    branches: dict[str, str] = manifest["nightly_branches"]
    repo_list = " ".join(repos)

    if channel == "stable":
        suffix = ""
        pkgbase = "lerp-desktop"
        pkgver = rel
        pin_lines = [
            "",
            "# Pinned commits synchronized from channels/stable.lock via packaging/sync.py",
        ]
        for r in repos:
            pin_lines.append(f"_{r}_commit={pins[r]}")
        pin_block = "\n".join(pin_lines) + "\n"
        source_lines = "\n".join(
            f'    "{r}::git+https://github.com/thelerp/{r}.git#commit=${{_{r}_commit}}"'
            for r in repos
        )
        pkgver_func = ""
        descs = {
            "DESC_HYPRLERP": "Lerp compositor (Hyprland fork with native titlebars, Liquid Glass, and Lua config)",
            "DESC_GREETLERP": "Lerp greetd fork with 2-VT KD_GRAPHICS seamless handover",
            "DESC_LERP_CORE": "Lerp pure C++23 core libraries, settings daemon, and native CLI/portal helpers",
            "DESC_LERPKIT": "Lerp pure C++23 UI SDK, pre-warmed worker pool, and Wayland shim",
            "DESC_LERP_SHELL": "Lerp pure C++23 desktop shell, greeter, lockscreen, and Settings plugin",
            "DESC_LERP": "Native C++23 Wayland desktop environment built on hyprlerp and LerpKit",
        }
        conflicts = {
            "CONFLICTS_HYPRLERP": "",
            "CONFLICTS_GREETLERP": "",
            "CONFLICTS_LERP_CORE": "",
            "CONFLICTS_LERPKIT": "",
            "CONFLICTS_LERP_SHELL": "",
            "CONFLICTS_LERP": "'lerp-bin' 'lerp-git'",
        }
    else:
        suffix = "-git"
        pkgbase = "lerp-desktop-git"
        pkgver = f"{rel}.r0.g0000000"
        pin_block = ""
        source_lines = "\n".join(
            f'    "{r}::git+https://github.com/thelerp/{r}.git#branch={branches[r]}"'
            for r in repos
        )
        pkgver_func = (
            "\npkgver() {\n"
            '    if [[ -d "$srcdir/lerp/.git" ]]; then\n'
            '        cd "$srcdir/lerp"\n'
            f"        printf '{rel}.r%s.g%s' \"$(git rev-list --count HEAD)\" \"$(git rev-parse --short HEAD)\"\n"
            "    else\n"
            f"        printf '{rel}.nightly'\n"
            "    fi\n"
            "}\n"
        )
        descs = {
            "DESC_HYPRLERP": "Lerp compositor (nightly git build, isolated under /usr/lib/hyprlerp)",
            "DESC_GREETLERP": "Lerp greetd fork with 2-VT KD_GRAPHICS seamless handover (nightly git build)",
            "DESC_LERP_CORE": "Lerp pure C++23 core libraries, settings daemon, and native CLI/portal helpers (nightly)",
            "DESC_LERPKIT": "Lerp pure C++23 UI SDK, pre-warmed worker pool, and Wayland shim (nightly)",
            "DESC_LERP_SHELL": "Lerp pure C++23 desktop shell, greeter, lockscreen, and Settings plugin (nightly)",
            "DESC_LERP": "Native C++23 Wayland desktop environment built on hyprlerp and LerpKit (nightly)",
        }
        conflicts = {
            "CONFLICTS_HYPRLERP": "\n    conflicts=('hyprlerp')",
            "CONFLICTS_GREETLERP": "\n    conflicts=('greetlerp')",
            "CONFLICTS_LERP_CORE": "\n    conflicts=('lerp-core')",
            "CONFLICTS_LERPKIT": "\n    conflicts=('lerpkit')",
            "CONFLICTS_LERP_SHELL": "\n    conflicts=('lerp-shell')",
            "CONFLICTS_LERP": "'lerp' 'lerp-bin'",
        }

    pkgnames = ["hyprlerp", "greetlerp", "lerp-core", "lerpkit", "lerp-shell", "lerp"]
    pkgname_list = " ".join(f"'{p}{suffix}'" for p in pkgnames)

    mapping = {
        "PKGBASE": pkgbase,
        "PKGNAME_LIST": pkgname_list,
        "PKGVER": pkgver,
        "PIN_BLOCK": pin_block,
        "SOURCE_LINES": source_lines,
        "SHA256SUMS": " ".join("'SKIP'" for _ in repos),
        "PKGVER_FUNC": pkgver_func,
        "REPO_LIST": repo_list,
        "SUFFIX": suffix,
        **descs,
        **conflicts,
    }
    return substitute(read_text(root / "packaging" / "arch" / "PKGBUILD.in"), mapping)


def render_fedora_spec(
    root: pathlib.Path,
    manifest: dict,
    rel: str,
    pins: dict[str, str],
    channel: str,
) -> str:
    repos: list[str] = manifest["repos"]
    branches: dict[str, str] = manifest["nightly_branches"]
    repo_list = " ".join(repos)
    lerp_bin_files = "\n".join(f"/usr/bin/{name}" for name in shipped_lerp_bins(root))

    if channel == "stable":
        pin_lines = ["", "# Pinned commits synchronized with channels/stable.lock via packaging/sync.py"]
        for r in repos:
            pad = " " * max(1, 16 - len(f"{r}_commit"))
            pin_lines.append(f"%global {r}_commit{pad}{pins[r]}")
        pin_block = "\n".join(pin_lines) + "\n"
        release = "1%{?dist}"
        source_lines = "\n".join(
            f"Source{i}:        https://github.com/thelerp/{r}/archive/%{{{r}_commit}}/{r}-%{{{r}_commit}}.tar.gz"
            for i, r in enumerate(repos)
        )
        text_fields = {
            "SUMMARY_LERP": "Native C++23 Wayland desktop environment built on hyprlerp and LerpKit",
            "DESC_LERP": "Native C++23 Wayland desktop environment built on hyprlerp and LerpKit,\nlinked against system Qt 6 and system libraries.",
            "SUMMARY_HYPRLERP": "Lerp compositor (Hyprland fork with native titlebars, Liquid Glass, and Lua config)",
            "DESC_HYPRLERP": "Lerp Wayland compositor fork installed cleanly into /usr/lib/hyprlerp so stock\nHyprland remains co-installable.",
            "SUMMARY_GREETLERP": "Lerp greetd fork with 2-VT KD_GRAPHICS seamless handover",
            "DESC_GREETLERP": "Lerp greetd login daemon installed into /usr/lib/greetlerp alongside\ngreetlerp.service.",
            "SUMMARY_LERP_CORE": "Lerp pure C++23 core libraries, settings daemon, and native CLI/portal helpers",
            "DESC_LERP_CORE": "Core C++23 native libraries (liblerp-settings-core, liblerp-files-core,\nliblerp-system-core, liblerp-system-bridges), lerp-settingsd, lerp-icon-cache,\nand lerp-dev / lerp-portal / lerp-syshelper.",
            "SUMMARY_LERPKIT": "Lerp pure C++23 UI SDK, pre-warmed worker pool, and Wayland shim",
            "DESC_LERPKIT": "GPU-accelerated C++23 desktop UI toolkit (liblerpkit, liblerpkit-qt-shim),\npre-warmed worker pool (lerpkit-pool, lerpkit-worker, lerpkit-launch),\nand thumbnail worker.",
            "SUMMARY_LERP_SHELL": "Lerp pure C++23 desktop shell, greeter, lockscreen, and Settings plugin",
            "DESC_LERP_SHELL": "Native C++23 desktop shell (lerp-shell, lerp-shell-ctl), Wayland greeter\nand lockscreen (lerp-greeter, lerp-lock), and Settings LerpKit plugin.",
            "CHANGELOG": f"* Wed Dec 30 2026 dpejoh <me@dpejoh.com> - {rel}-1\n- Pure C++23 native /usr packaging (zero QML)",
        }
    else:
        pin_block = ""
        release = "0.1.nightly%{?dist}"
        source_lines = "\n".join(
            f"Source{i}:        https://github.com/thelerp/{r}/archive/refs/heads/{branches[r]}.tar.gz#/{r}-{branches[r]}.tar.gz"
            for i, r in enumerate(repos)
        )
        text_fields = {
            "SUMMARY_LERP": "Native C++23 Wayland desktop environment built on hyprlerp and LerpKit (nightly)",
            "DESC_LERP": "Native C++23 Wayland desktop environment built on hyprlerp and LerpKit\n(nightly channel), linked against system Qt 6 and system libraries.",
            "SUMMARY_HYPRLERP": "Lerp compositor (nightly, Hyprland fork with native titlebars and Liquid Glass)",
            "DESC_HYPRLERP": "Lerp Wayland compositor fork (nightly channel) installed cleanly into\n/usr/lib/hyprlerp so stock Hyprland remains co-installable.",
            "SUMMARY_GREETLERP": "Lerp greetd fork with 2-VT KD_GRAPHICS seamless handover (nightly)",
            "DESC_GREETLERP": "Lerp greetd login daemon (nightly channel) installed into /usr/lib/greetlerp\nalongside greetlerp.service.",
            "SUMMARY_LERP_CORE": "Lerp pure C++23 core libraries, settings daemon, and native CLI/portal helpers (nightly)",
            "DESC_LERP_CORE": "Core C++23 native libraries (liblerp-settings-core, liblerp-files-core,\nliblerp-system-core, liblerp-system-bridges), lerp-settingsd, lerp-icon-cache,\nand lerp-dev / lerp-portal / lerp-syshelper (nightly channel).",
            "SUMMARY_LERPKIT": "Lerp pure C++23 UI SDK, pre-warmed worker pool, and Wayland shim (nightly)",
            "DESC_LERPKIT": "GPU-accelerated C++23 desktop UI toolkit (liblerpkit, liblerpkit-qt-shim),\npre-warmed worker pool, and thumbnail worker (nightly channel).",
            "SUMMARY_LERP_SHELL": "Lerp pure C++23 desktop shell, greeter, lockscreen, and Settings plugin (nightly)",
            "DESC_LERP_SHELL": "Native C++23 desktop shell (lerp-shell, lerp-shell-ctl), Wayland greeter\nand lockscreen (lerp-greeter, lerp-lock), and Settings plugin (nightly channel).",
            "CHANGELOG": f"* Wed Dec 30 2026 dpejoh <me@dpejoh.com> - {rel}-1\n- Nightly pure C++23 /usr native packaging (zero QML)",
        }

    prep_unpack_lines = "\n".join(
        f"tar -xf %{{SOURCE{i}}} -C src-tree && mv src-tree/{r}-* src-tree/{r}"
        for i, r in enumerate(repos)
    )

    mapping = {
        "PIN_BLOCK": pin_block,
        "VERSION": rel,
        "RELEASE": release,
        "SOURCE_LINES": source_lines,
        "PREP_UNPACK_LINES": prep_unpack_lines,
        "REPO_LIST": repo_list,
        "LERP_BIN_FILES": lerp_bin_files,
        **text_fields,
    }
    return substitute(read_text(root / "packaging" / "fedora" / "lerp.spec.in"), mapping)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Fail if any generated or mirrored file is out of sync")
    parser.add_argument("--lock", type=pathlib.Path, help="Override path to channels/stable.lock")
    parser.add_argument(
        "--arch-stable-out",
        type=pathlib.Path,
        help="Render only Arch stable PKGBUILD to this path",
    )
    args = parser.parse_args()

    root = pathlib.Path(__file__).resolve().parent.parent
    lock_path = args.lock or (root / "channels" / "stable.lock")
    manifest_path = root / "packaging" / "manifest.toml"

    with manifest_path.open("rb") as f:
        manifest = tomllib.load(f)
    rel, pins = load_pins(lock_path)
    tpl = render_session_templates(root)

    if args.arch_stable_out:
        content = render_arch_pkgbuild(root, manifest, rel, pins, "stable")
        if args.check:
            current = read_text(args.arch_stable_out) if args.arch_stable_out.exists() else ""
            if current != content:
                sys.stderr.writelines(
                    difflib.unified_diff(
                        current.splitlines(keepends=True),
                        content.splitlines(keepends=True),
                        fromfile=str(args.arch_stable_out),
                        tofile=f"{args.arch_stable_out} (generated)",
                    )
                )
                return 1
            return 0
        args.arch_stable_out.write_text(content, encoding="utf-8")
        return 0

    outputs: list[tuple[pathlib.Path, str, int]] = [
        (
            root / "packaging/arch/stable/PKGBUILD",
            render_arch_pkgbuild(root, manifest, rel, pins, "stable"),
            0o644,
        ),
        (
            root / "packaging/arch/nightly/PKGBUILD",
            render_arch_pkgbuild(root, manifest, rel, pins, "nightly"),
            0o644,
        ),
        (
            root / "packaging/arch/stable/greetlerp.install",
            tpl["greetlerp_install"],
            0o644,
        ),
        (
            root / "packaging/arch/nightly/greetlerp.install",
            tpl["greetlerp_install"],
            0o644,
        ),
        (
            root / "packaging/fedora/stable/lerp.spec",
            render_fedora_spec(root, manifest, rel, pins, "stable"),
            0o644,
        ),
        (
            root / "packaging/fedora/nightly/lerp.spec",
            render_fedora_spec(root, manifest, rel, pins, "nightly"),
            0o644,
        ),
        (
            root / "packaging/debian/common/lerp.install",
            render_debian_lerp_install(root),
            0o644,
        ),
        (
            root / "packaging/aur/lerp-bin/hyprlerp-session",
            read_text(root / "compositor/hyprlerp-session"),
            0o755,
        ),
        (
            root / "packaging/aur/lerp-bin/lerp-user-setup",
            read_text(root / "bin/lerp-user-setup"),
            0o755,
        ),
        (
            root / "packaging/aur/lerp-bin/THIRD_PARTY_NOTICES.md",
            read_text(root / "THIRD_PARTY_NOTICES.md")
            .replace(
                "[`LICENSE`](LICENSE)",
                "[`LICENSE`](https://github.com/thelerp/lerp/blob/main/LICENSE)",
            )
            .replace(
                "[`core/`](core/THIRD_PARTY_NOTICES.md)",
                "[`core/`](https://github.com/thelerp/lerp/blob/main/core/THIRD_PARTY_NOTICES.md)",
            ),
            0o644,
        ),
        (
            root / "packaging/aur/lerp-bin/lerp.desktop",
            tpl["desktop_native"] + "\n",
            0o644,
        ),
        (
            root / "packaging/aur/lerp-bin/lerp-lock.pam",
            tpl["pam_aur_system_auth"],
            0o644,
        ),
    ]

    drifted: list[pathlib.Path] = []
    for dest, expected, mode in outputs:
        current = read_text(dest) if dest.exists() else ""
        if current != expected:
            if args.check:
                drifted.append(dest)
                rel_p = dest.relative_to(root)
                sys.stderr.writelines(
                    difflib.unified_diff(
                        current.splitlines(keepends=True),
                        expected.splitlines(keepends=True),
                        fromfile=f"a/{rel_p}",
                        tofile=f"b/{rel_p} (expected)",
                    )
                )
            else:
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_text(expected, encoding="utf-8")
                os.chmod(dest, mode)
        elif not args.check:
            os.chmod(dest, mode)

    if args.check:
        if drifted:
            names = ", ".join(str(p.relative_to(root)) for p in drifted)
            print(
                f"packaging/sync.py --check: out of sync: {names}\n"
                "Run: python3 packaging/sync.py",
                file=sys.stderr,
            )
            return 1
        print(f"packaging/sync.py: {len(outputs)} generated/mirrored files in sync")
        return 0

    print(f"packaging/sync.py: synchronized {len(outputs)} files from manifest & templates")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
