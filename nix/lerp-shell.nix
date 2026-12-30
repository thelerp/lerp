{
  lib,
  stdenv,
  cmake,
  ninja,
  pkg-config,
  makeWrapper,
  qt6,
  pam,
  wayland,
  wayland-protocols,
  wayland-scanner,
  jq,
  hyprlerp,
  lerp-core,
  lerpkit,
  shellSrc,
  settingsSrc,
  greeterSrc,
}:
let
  greeterPath = lib.makeBinPath [
    hyprlerp
    lerp-core
    lerpkit
    jq
  ];
in
stdenv.mkDerivation {
  pname = "lerp-shell";
  version = "0.1.0";

  dontUnpack = true;
  dontWrapQtApps = true;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    makeWrapper
    qt6.qtshadertools
    wayland-scanner
  ];

  buildInputs = [
    qt6.qtbase
    qt6.qtdeclarative
    qt6.qtwayland
    pam
    wayland
    wayland-protocols
    lerp-core
    lerpkit
  ];

  buildPhase = ''
    runHook preBuild

    cmake -S "${shellSrc}" -B build-shell -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$out" \
      -DCMAKE_INSTALL_LIBDIR=lib \
      -DLerpKit_DIR="${lerpkit}/lib/cmake/LerpKit" \
      -DLerpCore_DIR="${lerp-core}/lib/cmake/LerpCore" \
      -DLERP_CORE_PREFIX="${lerp-core}" \
      -DBUILD_TESTING=OFF
    cmake --build build-shell -j"$NIX_BUILD_CORES"

    cmake -S "${greeterSrc}" -B build-greeter -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$out" \
      -DCMAKE_INSTALL_LIBDIR=lib \
      -DLerpKit_DIR="${lerpkit}/lib/cmake/LerpKit" \
      -DBUILD_TESTING=OFF
    cmake --build build-greeter -j"$NIX_BUILD_CORES"

    cmake -S "${settingsSrc}" -B build-settings -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$out" \
      -DCMAKE_INSTALL_LIBDIR=lib \
      -DLerpKit_DIR="${lerpkit}/lib/cmake/LerpKit" \
      -DLerpCore_DIR="${lerp-core}/lib/cmake/LerpCore" \
      -DLERP_CORE_PREFIX="${lerp-core}" \
      -DBUILD_TESTING=OFF
    cmake --build build-settings -j"$NIX_BUILD_CORES"

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    cmake --install build-shell
    cmake --install build-greeter

    mkdir -p _settings-stage
    DESTDIR="$PWD/_settings-stage" cmake --install build-settings
    mkdir -p "$out/lib/lerpkit"
    cp -a "_settings-stage/$out/lib/lerpkit"/liblerpkit-*.so "$out/lib/lerpkit/"

    mkdir -p "$out/share/lerp/greeter"
    for sub in config bin scripts; do
      if [ -d "${greeterSrc}/$sub" ]; then
        cp -a "${greeterSrc}/$sub" "$out/share/lerp/greeter/"
      fi
    done

    for greeterBin in "$out/bin/lerp-greeter-session" "$out/bin/lerp-greeter-run"; do
      if [ -x "$greeterBin" ]; then
        wrapProgram "$greeterBin" \
          --prefix PATH : "${greeterPath}:$out/bin" \
          --set-default LERP_GREETER_DIR "$out/share/lerp/greeter" \
          --set-default LERP_GREETER_HYPR_CONFIG "$out/share/lerp-greeter/hyprland.lua" \
          --set-default LERP_GREETER_RUN "$out/bin/lerp-greeter-run" \
          --set-default LERP_RUNTIME_PREFIX "${lerp-core}" \
          --set-default HYPRLERP_PREFIX "${hyprlerp}"
      fi
    done

    if [ -x "$out/bin/lerp-greeter-sync" ]; then
      wrapProgram "$out/bin/lerp-greeter-sync" \
        --prefix PATH : "${lib.makeBinPath [ jq ]}"
    fi

    runHook postInstall
  '';

  meta = with lib; {
    description = "Lerp pure C++23 desktop shell, greeter, lockscreen, and Settings plugin";
    homepage = "https://github.com/thelerp/shell";
    license = licenses.gpl3Plus;
    platforms = platforms.linux;
  };
}
