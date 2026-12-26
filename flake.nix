# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

{
  description = "JetFighter II port and reverse engineering tools";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      eachSystem = nixpkgs.lib.genAttrs systems;
      vrLibraries = eachSystem (system:
        let pkgs = import nixpkgs { inherit system; };
        in [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ]);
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
          unpackJetfighter3 = pkgs.writeShellApplication {
            name = "unpack-jetfighter3";
            runtimeInputs = [ pkgs._7zz pkgs.bchunk pkgs.coreutils pkgs.findutils ];
            text = builtins.readFile ./tools/unpack-jetfighter3.sh;
          };
          # The original program files on Unicorn, with SDL3 in place of DOS
          # and the PC hardware. Game files are a runtime argument.
          port = pkgs.stdenv.mkDerivation {
            pname = "jetfighter-port";
            version = "0.1.0";
            src = pkgs.lib.fileset.toSource {
              root = ./.;
              fileset = pkgs.lib.fileset.unions [
                ./CMakeLists.txt
                ./src
                ./tests
                ./third_party
              ];
            };
            nativeBuildInputs = [ pkgs.cmake pkgs.pkg-config ];
            buildInputs = [ pkgs.sdl3 pkgs.unicorn pkgs.openxr-loader ];
            # SteamVR's runtime loads these by name and does not know the
            # store; src/vr_headset.cpp loads them first.
            postFixup = ''
              patchelf --add-rpath ${pkgs.lib.makeLibraryPath vrLibraries.${system}} \
                "$out/bin/jetfighter-port"
            '';
            doCheck = true;
            meta.mainProgram = "jetfighter-port";
          };
        in {
          default = jetfighter;
          inherit jetfighter extractShr port;
          unpack-jetfighter3 = unpackJetfighter3;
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
        viewer = {
          type = "app";
          program = "${self.packages.${system}.port}/bin/jetfighter-viewer";
          meta.description = "Show the 3D models of an unpacked JetFighter II";
        };
      });

      checks = eachSystem (system:
        let
          pkgs = import nixpkgs { inherit system; };
          launcher = self.packages.${system}.jetfighter;
          extractShr = self.packages.${system}.extractShr;
        in {
          jetfighter = launcher;
          # Building the port also runs its machine and model tests.
          port = self.packages.${system}.port;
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
            inputsFrom = [ self.packages.${system}.port ];
            packages = [
              pkgs.nasm
              pkgs.dosbox-x
              pkgs._7zz
              pkgs.mtools
              pkgs.python3
              self.packages.${system}.extractShr
              self.packages.${system}.jetfighter
            ];
            shellHook = ''
              # For --vr with SteamVR, see postFixup of the port.
              export LD_LIBRARY_PATH=${pkgs.lib.makeLibraryPath vrLibraries.${system}}''${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
              case $- in
                *i*)
                  printf '%s\n' \
                    'JetFighter II' \
                    '=============' \
                    '  cmake -S . -B build && cmake --build build && ctest --test-dir build' \
                    '  build/jetfighter-port local/jf2-105' \
                    '  build/jetfighter-viewer local/jf2-105' \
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
