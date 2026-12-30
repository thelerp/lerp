{
  lib,
  stdenv,
  cmake,
  ninja,
  pkg-config,
  python3,
  qt6,
  freetype,
  wayland,
  wayland-protocols,
  wayland-scanner,
  lerpkitSrc,
}:
stdenv.mkDerivation {
  pname = "lerpkit";
  version = "1.0.0";

  src = lerpkitSrc;
  dontWrapQtApps = true;

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    python3
    qt6.qtshadertools
    wayland-scanner
  ];

  buildInputs = [
    qt6.qtbase
    qt6.qtdeclarative
    qt6.qtwayland
    freetype
    wayland
    wayland-protocols
  ];

  cmakeFlags = [
    "-DLERPKIT_BUILD_TESTS=OFF"
    "-DLERPKIT_BUILD_SHOWCASE=OFF"
  ];

  meta = with lib; {
    description = "Lerp pure C++23 UI SDK, pre-warmed worker pool, and Wayland shim";
    homepage = "https://github.com/thelerp/lerpkit";
    license = licenses.mit;
    platforms = platforms.linux;
  };
}
