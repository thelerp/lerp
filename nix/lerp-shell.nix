{
  lib,
  stdenvNoCC,
  makeWrapper,
  jq,
  hyprlerp,
  quicklerp,
  lerp-core,
  macSrc,
  greeterSrc,
}:
let
  greeterPath = lib.makeBinPath [
    hyprlerp
    quicklerp
    lerp-core
    jq
  ];
in
stdenvNoCC.mkDerivation {
  pname = "lerp-shell";
  version = "0.1.0";

  dontUnpack = true;

  nativeBuildInputs = [ makeWrapper ];

  installPhase = ''
    runHook preInstall

    mkdir -p "$out/share/lerp/defaults/config/quickshell" \
             "$out/share/lerp/greeter" \
             "$out/bin"

    if [ -d "${macSrc}/desktop" ]; then
      cp -a "${macSrc}/desktop" "$out/share/lerp/defaults/config/quickshell/Mac"
      [ -d "${macSrc}/settings" ] && cp -a "${macSrc}/settings" "$out/share/lerp/defaults/config/quickshell/LerpSettings"
      [ -d "${macSrc}/lock" ] && cp -a "${macSrc}/lock" "$out/share/lerp/defaults/config/quickshell/LerpLock"
      [ -d "${macSrc}/greeter" ] && cp -a "${macSrc}/greeter" "$out/share/lerp/defaults/config/quickshell/LerpGreeter"
      [ -d "${macSrc}/surface" ] && cp -a "${macSrc}/surface" "$out/share/lerp/defaults/config/quickshell/LerpSurfaceKit"
    else
      for shell in Mac LerpSettings LerpLock LerpGreeter LerpSurfaceKit; do
        if [ -d "${macSrc}/config/quickshell/$shell" ]; then
          cp -a "${macSrc}/config/quickshell/$shell" "$out/share/lerp/defaults/config/quickshell/"
        fi
      done
    fi

    for sub in qml config bin scripts; do
      if [ -d "${greeterSrc}/$sub" ]; then
        cp -a "${greeterSrc}/$sub" "$out/share/lerp/greeter/"
      fi
    done

    if [ -d "$out/share/lerp/defaults/config/quickshell/LerpGreeter" ]; then
      ln -sfn "$out/share/lerp/defaults/config/quickshell/LerpGreeter" "$out/share/lerp/greeter/ui"
    fi
    if [ -d "$out/share/lerp/defaults/config/quickshell/LerpSurfaceKit" ]; then
      mkdir -p "$out/share/lerp/greeter/qml/Look"
      ln -sfn "$out/share/lerp/defaults/config/quickshell/LerpSurfaceKit" "$out/share/lerp/greeter/qml/Look/Surface"
    fi
    if [ -f "$out/share/lerp/greeter/config/hyprland.lua" ] && [ ! -e "$out/share/lerp/greeter/hyprland.lua" ]; then
      ln -sfn "$out/share/lerp/greeter/config/hyprland.lua" "$out/share/lerp/greeter/hyprland.lua"
    fi

    for f in "${greeterSrc}/bin/"*; do
      if [ -f "$f" ]; then
        install -Dm755 "$f" "$out/bin/$(basename -- "$f")"
      fi
    done

    for greeterBin in "$out/bin/lerp-greeter-session" "$out/bin/lerp-greeter-run"; do
      if [ -x "$greeterBin" ]; then
        wrapProgram "$greeterBin" \
          --prefix PATH : "${greeterPath}:$out/bin" \
          --set-default LERP_GREETER_DIR "$out/share/lerp/greeter" \
          --set-default LERP_GREETER_UI "$out/share/lerp/defaults/config/quickshell/LerpGreeter" \
          --set-default LERP_GREETER_HYPR_CONFIG "$out/share/lerp/greeter/config/hyprland.lua" \
          --set-default LERP_GREETER_RUN "$out/bin/lerp-greeter-run" \
          --set-default LERP_GREETER_QS "${quicklerp}/bin/qs" \
          --set-default LERP_RUNTIME_PREFIX "${lerp-core}" \
          --set-default HYPRLERP_PREFIX "${hyprlerp}" \
          --prefix QML_IMPORT_PATH : "$out/share/lerp/greeter/qml:${lerp-core}/lib/lerp/qml:${lerp-core}/share/lerp/qml"
      fi
    done

    if [ -x "$out/bin/lerp-greeter-sync" ]; then
      wrapProgram "$out/bin/lerp-greeter-sync" \
        --prefix PATH : "${lib.makeBinPath [ jq ]}"
    fi

    runHook postInstall
  '';

  meta = with lib; {
    description = "Lerp Quickshell UI modules and LerpGreeter backend";
    homepage = "https://github.com/thelerp/mac";
    license = licenses.gpl3Plus;
    platforms = platforms.linux;
  };
}
