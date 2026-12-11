{
  lib,
  rustPlatform,
  pam,
  greetlerpSrc,
}:
rustPlatform.buildRustPackage {
  pname = "greetlerp";
  version = "0.10.3-lerp";

  src = greetlerpSrc;

  cargoLock = {
    lockFile = "${greetlerpSrc}/Cargo.lock";
  };

  buildInputs = [ pam ];

  cargoBuildFlags = [
    "-p"
    "greetd"
    "-p"
    "agreety"
  ];

  # Fakegreet integration tests require PAM/VT environment
  doCheck = false;

  meta = with lib; {
    description = "Lerp greetd fork with 2-VT KD_GRAPHICS seamless handover";
    homepage = "https://github.com/thelerp/greetlerp";
    license = licenses.gpl3Plus;
    platforms = platforms.linux;
  };
}
