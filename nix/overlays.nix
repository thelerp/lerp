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

  greetlerp = final.callPackage ./greetlerp.nix {
    greetlerpSrc = inputs.greetlerp;
  };

  lerp-core = final.callPackage ./lerp-core.nix {
    coreSrc = "${lerpSrc}/core";
    inherit lerpSrc;
  };

  lerpkit = final.callPackage ./lerpkit.nix {
    lerpkitSrc = inputs.lerpkit;
  };

  lerp-shell = final.callPackage ./lerp-shell.nix {
    shellSrc = inputs.shell;
    settingsSrc = inputs.settings;
    greeterSrc = "${lerpSrc}/greeter";
    inherit (final)
      hyprlerp
      lerp-core
      lerpkit
      ;
  };

  lerp = final.callPackage ./lerp.nix {
    inherit lerpSrc lerpRev;
    inherit (final)
      hyprlerp
      greetlerp
      lerp-core
      lerpkit
      lerp-shell
      ;
  };
}
