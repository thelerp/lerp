{
  lib,
  stdenvNoCC,
  makeWrapper,
  jq,
  curl,
  grim,
  slurp,
  wl-clipboard,
  libnotify,
  hypridle,
  xdg-user-dirs,
  hyprlerp,
  quicklerp,
  greetlerp,
  lerp-core,
  lerp-shell,
  lerpSrc,
  lerpRev ? "dev",
}:
let
  runtimePath = lib.makeBinPath [
    hyprlerp
    quicklerp
    greetlerp
    lerp-core
    lerp-shell
    jq
    curl
    grim
    slurp
    wl-clipboard
    libnotify
    hypridle
    xdg-user-dirs
  ];
in
stdenvNoCC.mkDerivation {
  pname = "lerp";
  version = "0.1.0-${lerpRev}";

  src = lerpSrc;

  nativeBuildInputs = [ makeWrapper ];

  dontBuild = true;

  installPhase = ''
    runHook preInstall

    mkdir -p "$out/bin" \
             "$out/share/lerp/lib" \
             "$out/share/lerp/themes" \
             "$out/share/lerp/defaults/config/hypr/conf.d" \
             "$out/share/lerp/defaults/share/applications" \
             "$out/share/applications" \
             "$out/share/wayland-sessions"

    for f in bin/*; do
      if [ -f "$f" ]; then
        install -Dm755 "$f" "$out/bin/$(basename -- "$f")"
      fi
    done
    install -Dm755 compositor/hyprlerp-session "$out/bin/hyprlerp-session"
    install -Dm644 lib/lerp-common.sh "$out/share/lerp/lib/lerp-common.sh"

    cp -a config/hypr/. "$out/share/lerp/defaults/config/hypr/"
    if [ -f "$out/share/lerp/defaults/config/hypr/user/99-local.lua" ]; then
      cp -a "$out/share/lerp/defaults/config/hypr/user/99-local.lua" \
            "$out/share/lerp/defaults/config/hypr/conf.d/99-local.lua"
      rm -rf "$out/share/lerp/defaults/config/hypr/user"
    fi
    if [ -d config/hypr-lerp ]; then
      cp -a config/hypr-lerp "$out/share/lerp/defaults/config/hypr-lerp"
    fi
    if [ -d config/themes ]; then
      cp -a config/themes/. "$out/share/lerp/themes/"
    fi

    # Symlink lerp-shell defaults and lerp-core QML modules into the unified $out/share/lerp/defaults tree
    cp -a "${lerp-shell}/share/lerp/defaults/config/quickshell" \
          "$out/share/lerp/defaults/config/quickshell"
    # Expose themes, lib, greeter, and LerpCore QML under $LERP_DESKTOP_DIR/share/lerp for lerp-user-setup
    mkdir -p "$out/share/lerp/defaults/share/lerp/qml"
    ln -sfn "$out/share/lerp/themes" "$out/share/lerp/defaults/share/lerp/themes"
    ln -sfn "$out/share/lerp/lib" "$out/share/lerp/defaults/share/lerp/lib"
    ln -sfn "${lerp-shell}/share/lerp/greeter" "$out/share/lerp/defaults/share/lerp/greeter"
    ln -sfn "${lerp-core}/share/lerp/qml/Lerp/Core" "$out/share/lerp/defaults/share/lerp/qml/Lerp/Core"
    ln -sfn "${lerp-shell}/share/lerp/greeter" "$out/share/lerp/greeter"
    ln -sfn "${lerp-core}/share/lerp/qml" "$out/share/lerp/qml"

    install -Dm644 applications/org.lerp.Settings.desktop \
      "$out/share/applications/org.lerp.Settings.desktop"
    install -Dm644 applications/mimeapps.list \
      "$out/share/lerp/defaults/share/applications/mimeapps.list"
    install -Dm644 applications/xdg-terminals.list \
      "$out/share/lerp/defaults/share/xdg-terminals.list"

    cat > "$out/share/wayland-sessions/lerp.desktop" <<EOF
    [Desktop Entry]
    Name=Lerp
    Comment=Lerp desktop session (hyprlerp)
    Exec=$out/bin/hyprlerp-session
    Type=Application
    DesktopNames=Hyprland
    EOF

    printf 'nix-%s\n' "${lerpRev}" > "$out/share/lerp/.version"

    if [ -x "$out/bin/hyprlerp-session" ]; then
      wrapProgram "$out/bin/hyprlerp-session" \
        --prefix PATH : "${runtimePath}:$out/bin:${lerp-core}/bin:${lerp-core}/libexec/lerp" \
        --set HYPRLERP_PREFIX "${hyprlerp}" \
        --set-default LERP_DESKTOP_DIR "$out/share/lerp/defaults" \
        --set-default LERP_RUNTIME_PREFIX "${lerp-core}" \
        --prefix QML_IMPORT_PATH : "${lerp-core}/lib/lerp/qml:${lerp-core}/share/lerp/qml"
    fi

    for wrapbin in \
      "$out/bin/lerp-user-setup" \
      "$out/bin/lerp-start" \
      "$out/bin/lerp-settings" \
      "$out/bin/lerp"; do
      if [ -x "$wrapbin" ]; then
        wrapProgram "$wrapbin" \
          --prefix PATH : "${runtimePath}:$out/bin:${lerp-core}/bin:${lerp-core}/libexec/lerp" \
          --set-default LERP_DESKTOP_DIR "$out/share/lerp/defaults" \
          --set-default LERP_RUNTIME_PREFIX "${lerp-core}" \
          --prefix QML_IMPORT_PATH : "${lerp-core}/lib/lerp/qml:${lerp-core}/share/lerp/qml"
      fi
    done

    runHook postInstall
  '';

  passthru.providedSessions = [ "lerp" ];

  meta = with lib; {
    description = "macOS-inspired Wayland desktop environment built on hyprlerp and quicklerp";
    homepage = "https://github.com/thelerp/lerp";
    license = licenses.gpl3Plus;
    platforms = platforms.linux;
  };
}
