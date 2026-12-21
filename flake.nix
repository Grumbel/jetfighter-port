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
          # blast.c is Mark Adler's PKWARE DCL decompressor (its own
          # license, kept in the source). The archive itself stays outside
          # the Nix store; the script reads it at runtime.
          extractShr = pkgs.stdenv.mkDerivation {
            pname = "jf2-extract-shr";
            version = "1";
            src = ./tools/shr;
            dontConfigure = true;
            buildPhase = ''
              runHook preBuild
              $CC -O2 -Wall -Wextra -o jf2-extract-shr extract_shr.c blast.c
              runHook postBuild
            '';
            installPhase = ''
              runHook preInstall
              install -Dm755 jf2-extract-shr "$out/bin/jf2-extract-shr"
              runHook postInstall
            '';
          };
          # Disk images and the v1.05wp archive stay outside the Nix store.
          jetfighter = pkgs.writeShellApplication {
            name = "jetfighter";
            runtimeInputs = [
              pkgs.dosbox-x
              pkgs._7zz
              pkgs.mtools
              pkgs.coreutils
              extractShr
            ];
            text = ''
              export JETFIGHTER_PROG=jetfighter
              exec ${pkgs.bash}/bin/bash ${self}/tools/jetfighter.sh "$@"
            '';
          };
        in {
          default = jetfighter;
          inherit jetfighter extractShr;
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
          extractShr = self.packages.${system}.extractShr;
        in {
          jetfighter = launcher;
          help = pkgs.runCommand "jetfighter-help" {
            nativeBuildInputs = [ launcher ];
          } ''
            jetfighter --help > "$out"
            grep -q 'Run JetFighter II in DOSBox-X' "$out"
            grep -q 'v1.05wp' "$out"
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
          missing-shr = pkgs.runCommand "jetfighter-missing-shr" {
            nativeBuildInputs = [ launcher ];
          } ''
            if jetfighter --source v105 --shr /no/such/jf2.shr; then
              echo 'expected a missing SHR archive to fail' >&2
              exit 1
            fi
            touch "$out"
          '';
          extract-usage = pkgs.runCommand "jf2-extract-shr-usage" {
            nativeBuildInputs = [ extractShr ];
          } ''
            if jf2-extract-shr; then
              echo 'expected jf2-extract-shr without arguments to fail' >&2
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
              self.packages.${system}.extractShr
              self.packages.${system}.jetfighter
            ];
            shellHook = ''
              case $- in
                *i*)
                  printf '%s\n' \
                    'JetFighter II' \
                    '=============' \
                    '  jetfighter                       v1.05wp in DOSBox-X when _f2.shr is present' \
                    '  jetfighter --instant             VGA, then Instant Flight' \
                    '  jetfighter --source floppy       1991 disk images' \
                    '  jetfighter --install-only        Unpack without starting DOSBox-X' \
                    '  jetfighter --help' \
                    'v1.05wp is ../JetFighter-II-Advanced-Tactical-Fighter_DOS_EN/jetfighter-ii/_f2.shr' \
                    'and installs into ./local/jf2-105.' \
                    'Floppy images default to ../002753_jet_fighter_2 and install into ./local/jf2.' \
                    'Neither directory is committed. See docs/findings.md.'
                  ;;
              esac
            '';
          };
        });
    };
}
