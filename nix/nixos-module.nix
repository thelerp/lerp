{ self }:
{
  config,
  lib,
  pkgs,
  ...
}:
let
  cfg = config.services.lerp;
  system = pkgs.stdenv.hostPlatform.system;
  defaultPkg = self.packages.${system}.lerp;
in
{
  options.services.lerp = {
    enable = lib.mkEnableOption "Lerp Wayland desktop environment (hyprlerp + LerpKit)";

    package = lib.mkOption {
      type = lib.types.package;
      default = defaultPkg;
      description = "The lerp desktop package to install.";
    };

    xwayland.enable = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = "Enable XWayland support in hyprlerp.";
    };

    greeter.enable = lib.mkOption {
      type = lib.types.bool;
      default = false;
      description = "Enable greetlerp (greetd fork) with native LerpGreeter.";
    };
  };

  config = lib.mkIf cfg.enable {
    nixpkgs.overlays = [ self.overlays.default ];

    programs.hyprland = {
      enable = true;
      package = pkgs.hyprlerp;
      xwayland.enable = cfg.xwayland.enable;
    };

    services.displayManager.sessionPackages = [ cfg.package ];

    security.pam.services.lerp-lock = { };

    services.dbus.packages = [ pkgs.lerp-core ];
    systemd.packages = [ pkgs.lerp-core ];

    environment.systemPackages = [
      cfg.package
      pkgs.lerp-core
      pkgs.lerpkit
      pkgs.lerp-shell
    ];

    systemd.tmpfiles.rules = lib.mkIf cfg.greeter.enable [
      "d /etc/lerp-greeter 0755 root root -"
      "d /var/lib/lerp-greeter 0750 greeter greeter -"
      "d /var/cache/lerp-greeter 0755 root root -"
      "d /var/cache/lerp-greeter/users 0755 root root -"
    ];

    services.greetd = lib.mkIf cfg.greeter.enable {
      enable = true;
      package = pkgs.greetlerp;
      settings = {
        terminal.vt = "next";
        default_session = {
          command = "${pkgs.lerp-shell}/bin/lerp-greeter-session";
          user = "greeter";
        };
      };
    };
  };
}
