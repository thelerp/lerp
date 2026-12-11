{
  lib,
  stdenvNoCC,
  macSrc,
  greeterSrc,
}:
stdenvNoCC.mkDerivation {
  pname = "lerp-shell";
  version = "0.1.0";

  dontUnpack = true;

  installPhase = ''
    runHook preInstall

    mkdir -p "$out/share/lerp/defaults/config/quickshell" \
             "$out/share/lerp/greeter" \
             "$out/bin"

    for shell in Mac LerpSettings LerpLock LerpGreeter LerpSurfaceKit; do
      if [ -d "${macSrc}/config/quickshell/$shell" ]; then
        cp -a "${macSrc}/config/quickshell/$shell" "$out/share/lerp/defaults/config/quickshell/"
      fi
    done

    for sub in qml config bin scripts; do
      if [ -d "${greeterSrc}/$sub" ]; then
        cp -a "${greeterSrc}/$sub" "$out/share/lerp/greeter/"
      fi
    done

    for f in "${greeterSrc}/bin/"*; do
      if [ -f "$f" ]; then
        install -Dm755 "$f" "$out/bin/$(basename -- "$f")"
      fi
    done

    runHook postInstall
  '';

  meta = with lib; {
    description = "Lerp Quickshell UI modules and LerpGreeter backend";
    homepage = "https://github.com/thelerp/mac";
    license = licenses.gpl3Plus;
    platforms = platforms.linux;
  };
}
