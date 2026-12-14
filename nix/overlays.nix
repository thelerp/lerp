{
  self,
  lib,
  inputs,
}:
final: prev:
let
  system = final.stdenv.hostPlatform.system;
  lerpRev = self.shortRev or self.dirtyShortRev or "dev";
  lerpSrc = self;
in
{
  hyprlerp = inputs.hyprlerp.packages.${system}.hyprland;
  quicklerp = inputs.quicklerp.packages.${system}.quickshell;

  greetlerp = final.callPackage ./greetlerp.nix {
    greetlerpSrc = inputs.greetlerp;
  };

  lerp-core = final.callPackage ./lerp-core.nix {
    coreSrc = "${lerpSrc}/core";
    inherit lerpSrc;
  };

  lerp-shell = final.callPackage ./lerp-shell.nix {
    macSrc = inputs.mac;
    greeterSrc = "${lerpSrc}/greeter";
    inherit (final)
      hyprlerp
      quicklerp
      lerp-core
      ;
  };

  lerp = final.callPackage ./lerp.nix {
    inherit lerpSrc lerpRev;
    inherit (final)
      hyprlerp
      quicklerp
      greetlerp
      lerp-core
      lerp-shell
      ;
  };
}
