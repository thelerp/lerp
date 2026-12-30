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
  coreSrc,
  lerpSrc,
}:
stdenv.mkDerivation {
  pname = "lerp-core";
  version = "0.1.0";

  dontUnpack = true;
  dontWrapQtApps = true;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    wayland-scanner
  ];

  buildInputs = [
    qt6.qtbase
    qt6.qtsvg
    qt6.qtwayland
    zlib
    wayland
    glib
    libpulseaudio
  ];

  buildPhase = ''
    runHook preBuild

    cmake -S "${coreSrc}" -B build-core -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$out" \
      -DCMAKE_INSTALL_LIBDIR=lib \
      -DCMAKE_INSTALL_LIBEXECDIR=libexec \
      -DSETTINGSCORE_INSTALL_SYSHELPER=ON \
      -DSETTINGSCORE_BUILD_TESTS=OFF \
      -DSETTINGSCORE_SCHEMA_DIR="${coreSrc}/settings/schema"
    cmake --build build-core -j"$NIX_BUILD_CORES"

    cmake -S "${lerpSrc}/tools/lerp-dev" -B build-lerp-dev -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$out" \
      -DCMAKE_INSTALL_LIBEXECDIR=libexec \
      -DCMAKE_DISABLE_FIND_PACKAGE_LerpKit=ON \
      -DLERPDEV_BUILD_TESTS=OFF
    cmake --build build-lerp-dev -j"$NIX_BUILD_CORES"

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    cmake --install build-core
    cmake --install build-lerp-dev

    mkdir -p "$out/bin"
    for f in "${coreSrc}/bin/"*; do
      if [ -f "$f" ]; then
        install -Dm755 "$f" "$out/bin/$(basename -- "$f")"
      fi
    done

    runHook postInstall
  '';

  meta = with lib; {
    description = "Lerp pure C++23 core libraries, settings daemon, and native CLI/portal helpers";
    homepage = "https://github.com/thelerp/lerp";
    license = licenses.gpl3Plus;
    platforms = platforms.linux;
  };
}
