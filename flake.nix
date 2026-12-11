{
  description = "Lerp — macOS-inspired Wayland desktop built on hyprlerp and quicklerp";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    systems.url = "github:nix-systems/default-linux";

    hyprlerp = {
      url = "github:thelerp/hyprlerp";
      inputs.nixpkgs.follows = "nixpkgs";
      inputs.systems.follows = "systems";
    };

    quicklerp = {
      url = "github:thelerp/quicklerp/quicklerp";
      inputs.nixpkgs.follows = "nixpkgs";
    };

    greetlerp = {
      url = "github:thelerp/greetlerp/greetlerp";
      flake = false;
    };

    core = {
      url = "github:thelerp/core";
      flake = false;
    };

    mac = {
      url = "github:thelerp/mac";
      flake = false;
    };

    greeter = {
      url = "github:thelerp/greeter";
      flake = false;
    };
  };

  outputs =
    inputs@{
      self,
      nixpkgs,
      systems,
      ...
    }:
    let
      inherit (nixpkgs) lib;
      eachSystem = lib.genAttrs (import systems);
      pkgsFor = eachSystem (
        system:
        import nixpkgs {
          localSystem = system;
          overlays = [ self.overlays.default ];
        }
      );
    in
    {
      overlays.default = import ./nix/overlays.nix { inherit self lib inputs; };

      packages = eachSystem (system: {
        default = pkgsFor.${system}.lerp;
        inherit (pkgsFor.${system})
          lerp
          lerp-core
          lerp-shell
          hyprlerp
          quicklerp
          greetlerp
          ;
      });

      nixosModules = {
        default = self.nixosModules.lerp;
        lerp = import ./nix/nixos-module.nix { inherit self; };
      };

      devShells = eachSystem (system: {
        default = pkgsFor.${system}.mkShell {
          name = "lerp-dev-shell";
          inputsFrom = [ pkgsFor.${system}.lerp-core ];
          packages = with pkgsFor.${system}; [
            cmake
            ninja
            pkg-config
            jq
            shellcheck
          ];
        };
      });
    };
}
