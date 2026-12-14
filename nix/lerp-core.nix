{
  lib,
  stdenv,
  cmake,
  ninja,
  pkg-config,
  qt6,
  zlib,
  wayland,
  wayland-scanner,
  glib,
  libpulseaudio,
  cups,
  sane-backends,
  flatpak,
  ffmpeg,
  coreSrc,
  lerpSrc,
}:
stdenv.mkDerivation {
  pname = "lerp-core";
  version = "0.1.0";

  srcs = [
    coreSrc
    lerpSrc
  ];
  sourceRoot = ".";

  dontWrapQtApps = true;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    qt6.qtdeclarative
    wayland-scanner
  ];

  buildInputs = [
    qt6.qtbase
    qt6.qtdeclarative
    qt6.qtwayland
    zlib
    wayland
    glib
    libpulseaudio
    cups
    sane-backends
    flatpak
    ffmpeg
  ];

  buildPhase = ''
    runHook preBuild

    cmake -S "${coreSrc}/settings-core" -B build-settings-core -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$out" \
      -DCMAKE_INSTALL_LIBDIR=lib \
      -DCMAKE_INSTALL_LIBEXECDIR=libexec \
      -DSETTINGSCORE_QML_INSTALL_DIR=lib/lerp/qml \
      -DSETTINGSCORE_INSTALL_SYSHELPER=ON \
      -DSETTINGSCORE_BUILD_TESTS=OFF \
      -DSETTINGSCORE_SCHEMA_DIR="${coreSrc}/qml/Lerp/Core/settings/schema"
    cmake --build build-settings-core -j"$NIX_BUILD_CORES"

    cmake -S "${lerpSrc}/tools/lerp-dev" -B build-lerp-dev -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$out" \
      -DCMAKE_INSTALL_LIBEXECDIR=libexec \
      -DLERPDEV_BUILD_TESTS=OFF
    cmake --build build-lerp-dev -j"$NIX_BUILD_CORES"

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    cmake --install build-settings-core
    cmake --install build-lerp-dev

    mkdir -p "$out/share/lerp/qml" "$out/bin"
    cp -a "${coreSrc}/qml/Lerp/Core" "$out/share/lerp/qml/"
    for f in "${coreSrc}/bin/"*; do
      if [ -f "$f" ]; then
        install -Dm755 "$f" "$out/bin/$(basename -- "$f")"
      fi
    done

    runHook postInstall
  '';

  meta = with lib; {
    description = "Lerp C++ QML modules, LerpCore services, and native CLI/portal helpers";
    homepage = "https://github.com/thelerp/core";
    license = licenses.gpl3Plus;
    platforms = platforms.linux;
  };
}
