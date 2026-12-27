#!/usr/bin/env bash
# Packages Lerp's desktop layer (Lua configs, helpers, greeter installer/config,
# lockscreen assets, themes, fontconfig/GTK/cursor defaults) into lerp-desktop-<ver>.tar.zst.
set -euo pipefail

# shellcheck source=common.sh
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

VERSION="${1:-dev}"
STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT

mkdir -p "$STAGE"/{config/fontconfig/conf.d,config/hypr/conf.d,share/lerp/settings/schema,share/lerp/themes,share/lerp/lib,share/lerp/wallpapers,share/applications,share/icons/default,bin}

# Core helpers & settings schemas (in-tree under lerp/core)
CORE_SRC="$LERP_REPO/core"
[ -d "$CORE_SRC/settings/schema" ] || CORE_SRC="$ROOT/core"
cp -a "$CORE_SRC/bin/." "$STAGE/bin/"
if [ -d "$CORE_SRC/settings/schema" ]; then
    cp -a "$CORE_SRC/settings/schema"/*.json "$STAGE/share/lerp/settings/schema/"
fi

# Opt-in greetd greeter config, helpers & installer (in-tree under lerp/greeter)
GREETER_SRC="$LERP_REPO/greeter"
if [ ! -d "$GREETER_SRC/scripts" ] || [ ! -d "$GREETER_SRC/config" ]; then
    GREETER_SRC="$ROOT/greeter"
fi
if [ -d "$GREETER_SRC/scripts" ] && [ -d "$GREETER_SRC/config" ]; then
    mkdir -p "$STAGE/share/lerp/greeter"
    for sub in config bin scripts; do
        [ -d "$GREETER_SRC/$sub" ] && cp -a "$GREETER_SRC/$sub" "$STAGE/share/lerp/greeter/"
    done
fi

# Default wallpapers and optional look assets (staged under share/lerp/wallpapers).
# Shell, Settings, and Greeter binaries ship in lerp-runtime.
if [ -d "$ROOT/mac/desktop/assets/wallpapers" ]; then
    cp -a "$ROOT/mac/desktop/assets/wallpapers/." "$STAGE/share/lerp/wallpapers/"
fi
if [ -d "$LERP_REPO/assets/wallpapers" ]; then
    cp -a "$LERP_REPO/assets/wallpapers/." "$STAGE/share/lerp/wallpapers/"
fi
if [ -d "$ROOT/mac/lock" ] || [ -d "$ROOT/mac/surface" ]; then
    mkdir -p "$STAGE/config/quickshell"
    [ -d "$ROOT/mac/lock" ] && cp -a "$ROOT/mac/lock" "$STAGE/config/quickshell/LerpLock"
    [ -d "$ROOT/mac/surface" ] && cp -a "$ROOT/mac/surface" "$STAGE/config/quickshell/LerpSurfaceKit"
fi
if [ -f "$ROOT/mac/compositor/hyprland.lua" ]; then
    cp -a "$ROOT/mac/compositor/hyprland.lua" "$STAGE/config/hypr/look.lua"
fi

# Hyprland Lua configs + helpers
cp -a "$LERP_REPO/config/hypr/." "$STAGE/config/hypr/"
if [ -f "$LERP_REPO/config/hypr/user/99-local.lua" ]; then
    cp -a "$LERP_REPO/config/hypr/user/99-local.lua" "$STAGE/config/hypr/conf.d/99-local.lua"
    rm -rf "$STAGE/config/hypr/user"
fi
[ -d "$LERP_REPO/config/hypr-lerp" ] && cp -a "$LERP_REPO/config/hypr-lerp" "$STAGE/config/hypr-lerp"
[ -d "$LERP_REPO/config/themes" ] && cp -a "$LERP_REPO/config/themes/." "$STAGE/share/lerp/themes/"
cp -a "$LERP_REPO/bin/." "$STAGE/bin/"
cp -a "$LERP_REPO/lib/lerp-common.sh" "$STAGE/share/lerp/lib/"
cp -a "$LERP_REPO/applications/org.lerp.Settings.desktop" "$LERP_REPO/applications/mimeapps.list" "$STAGE/share/applications/"
cp -a "$LERP_REPO/applications/xdg-terminals.list" "$STAGE/share/"

# Fontconfig: Inter (sans) + JetBrainsMono Nerd Font (mono) + Apple Color Emoji (emoji fallback)
cat > "$STAGE/config/fontconfig/conf.d/55-lerp-fonts.conf" <<'EOF'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
  <match target="pattern">
    <test name="family" compare="eq"><string>sans-serif</string></test>
    <edit name="family" mode="prepend" binding="strong"><string>Inter</string></edit>
  </match>
  <match target="pattern">
    <test name="family" compare="eq"><string>system-ui</string></test>
    <edit name="family" mode="prepend" binding="strong"><string>Inter</string></edit>
  </match>
  <match target="pattern">
    <test name="family" compare="eq"><string>ui-sans-serif</string></test>
    <edit name="family" mode="prepend" binding="strong"><string>Inter</string></edit>
  </match>
  <match target="pattern">
    <test name="family" compare="eq"><string>ui-rounded</string></test>
    <edit name="family" mode="prepend" binding="strong"><string>Inter</string></edit>
  </match>
  <match target="pattern">
    <test name="family" compare="eq"><string>monospace</string></test>
    <edit name="family" mode="prepend" binding="strong"><string>JetBrainsMonoNL Nerd Font</string></edit>
  </match>
  <match target="pattern">
    <test name="family" compare="eq"><string>ui-monospace</string></test>
    <edit name="family" mode="prepend" binding="strong"><string>JetBrainsMonoNL Nerd Font</string></edit>
  </match>
</fontconfig>
EOF

cat > "$STAGE/config/fontconfig/conf.d/75-apple-emoji.conf" <<'EOF'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
  <alias binding="strong"><family>emoji</family><prefer><family>Apple Color Emoji</family></prefer></alias>
  <alias><family>sans-serif</family><prefer><family>Inter</family><family>Apple Color Emoji</family></prefer></alias>
  <alias><family>serif</family><prefer><family>Apple Color Emoji</family></prefer></alias>
  <alias><family>monospace</family><prefer><family>JetBrainsMonoNL Nerd Font</family><family>Apple Color Emoji</family></prefer></alias>
  <match target="pattern">
    <test name="family"><string>Noto Color Emoji</string></test>
    <edit name="family" mode="prepend" binding="strong"><string>Apple Color Emoji</string></edit>
  </match>
</fontconfig>
EOF

# GTK 3 & GTK 4 defaults
for gtkdir in gtk-3.0 gtk-4.0; do
    mkdir -p "$STAGE/config/$gtkdir"
    cat > "$STAGE/config/$gtkdir/settings.ini" <<'EOF'
[Settings]
gtk-font-name=Inter 10
gtk-icon-theme-name=MacOS-Like-Dark
gtk-cursor-theme-name=MacOS-Like-Dark
gtk-cursor-theme-size=24
gtk-decoration-layout=:minimize,maximize,close
gtk-application-prefer-dark-theme=1
EOF
done

# Default XCursor fallback
cat > "$STAGE/share/icons/default/index.theme" <<'EOF'
[Icon Theme]
Name=Default
Comment=Lerp Default Cursor Theme
Inherits=MacOS-Like-Dark,Adwaita
EOF

# Hyprland cursor and icon theme env (default terminal auto-detected in 70-binds.lua)
cat > "$STAGE/config/hypr/conf.d/31-lerp-appearance.lua" <<'EOF'
hl.env("XCURSOR_THEME", "MacOS-Like-Dark")
hl.env("HYPRCURSOR_THEME", "MacOS-Like-Dark")
hl.env("HYPRCURSOR_SIZE", "24")
hl.env("QS_ICON_THEME", "MacOS-Like-Dark")
EOF

find "$STAGE" \( -name '.git' -o -name '__pycache__' \) -prune -exec rm -rf {} + 2>/dev/null || true
find "$STAGE" -name '*.pyc' -delete 2>/dev/null || true

pack_tar_zst "$STAGE" "$OUT_DIR/lerp-desktop-${VERSION}.tar.zst"
