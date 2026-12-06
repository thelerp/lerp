#!/bin/sh
# Install the "Lerp" login session.
#
#   compositor/install-session.sh
#
# 1. Copies hyprlerp-session to $XDG_BIN_HOME (default ~/.local/bin) and /usr/local/bin.
# 2. Writes /usr/share/wayland-sessions/lerp.desktop, pointing at /usr/local/bin/hyprlerp-session.
#    That directory is root-owned, so this step runs `sudo install` and asks for
#    your password. Nothing else needs root.
#
# Remove it again with:
#   sudo rm /usr/share/wayland-sessions/lerp.desktop
set -eu

here=$(cd "$(dirname "$0")" && pwd)
bindir=${XDG_BIN_HOME:-$HOME/.local/bin}
sysbin=/usr/local/bin/hyprlerp-session

install -Dm755 "$here/hyprlerp-session" "$bindir/hyprlerp-session"
echo "installed $bindir/hyprlerp-session"

entry=$(mktemp)
trap 'rm -f "$entry"' EXIT
cat > "$entry" <<EOF
[Desktop Entry]
Name=Lerp
Comment=Lerp desktop session
Exec=$sysbin
TryExec=$sysbin
Type=Application
DesktopNames=Hyprland
EOF

echo "installing $sysbin and /usr/share/wayland-sessions/lerp.desktop (needs sudo):"
sed 's/^/    /' "$entry"
sudo install -Dm755 "$here/hyprlerp-session" "$sysbin"
sudo install -Dm644 "$entry" /usr/share/wayland-sessions/lerp.desktop
echo "done: pick \"Lerp\" from the session menu on the login screen"
