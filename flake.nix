# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

{
  description = "JetFighter II reverse engineering tools";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      eachSystem = nixpkgs.lib.genAttrs systems;
    in {
      packages = eachSystem (system:
        let
          pkgs = import nixpkgs { inherit system; };
          # Original disks stay outside the Nix store. The script reads them
          # from the caller's filesystem at runtime.
          jetfighter = pkgs.writeShellApplication {
            name = "jetfighter";
            runtimeInputs = [
              pkgs.dosbox-x
              pkgs._7zz
              pkgs.mtools
              pkgs.coreutils
            ];
            text = ''
              export JETFIGHTER_PROG=jetfighter
              exec ${pkgs.bash}/bin/bash ${self}/tools/jetfighter.sh "$@"
            '';
          };
        in {
          default = jetfighter;
          inherit jetfighter;
        });

      apps = eachSystem (system: {
        default = {
          type = "app";
          program = "${self.packages.${system}.jetfighter}/bin/jetfighter";
          meta.description = "Unpack JetFighter II and run it in DOSBox-X";
        };
        jetfighter = {
          type = "app";
          program = "${self.packages.${system}.jetfighter}/bin/jetfighter";
          meta.description = "Unpack JetFighter II and run it in DOSBox-X";
        };
      });

      checks = eachSystem (system:
        let
          pkgs = import nixpkgs { inherit system; };
          launcher = self.packages.${system}.jetfighter;
        in {
          jetfighter = launcher;
          help = pkgs.runCommand "jetfighter-help" {
            nativeBuildInputs = [ launcher ];
          } ''
            jetfighter --help > "$out"
            grep -q 'Run JetFighter II in DOSBox-X' "$out"
          '';
          missing-disks = pkgs.runCommand "jetfighter-missing-disks" {
            nativeBuildInputs = [ launcher ];
          } ''
            if jetfighter --disks /no/such/jetfighter-disks; then
              echo 'expected a missing disk directory to fail' >&2
              exit 1
            fi
            touch "$out"
          '';
        });

      devShells = eachSystem (system:
        let pkgs = import nixpkgs { inherit system; };
        in {
          default = pkgs.mkShell {
            packages = [
              pkgs.dosbox-x
              pkgs._7zz
              pkgs.mtools
              pkgs.python3
              self.packages.${system}.jetfighter
            ];
            shellHook = ''
              case $- in
                *i*)
                  printf '%s\n' \
                    'JetFighter II' \
                    '=============' \
                    '  jetfighter                       VGA in DOSBox-X' \
                    '  jetfighter --video ask           Leave the video menu' \
                    '  jetfighter --install-only        Unpack disks into ./local/jf2' \
                    '  jetfighter --help' \
                    'Disk images default to ../002753_jet_fighter_2.' \
                    'The install directory is ./local/jf2 and is not committed.'
                  ;;
              esac
            '';
          };
        });
    };
}
