# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

{
  description = "JetFighter I, II and III port and reverse engineering tools";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      eachSystem = nixpkgs.lib.genAttrs systems;
      vrLibraries = eachSystem (system:
        let pkgs = import nixpkgs { inherit system; };
        in [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ]);
      versionBase = nixpkgs.lib.fileContents ./VERSION;
      version =
        if nixpkgs.lib.hasInfix "-dev" versionBase
        then "${versionBase}.${toString (self.revCount or 0)}+g${self.shortRev or self.dirtyShortRev or "dirty"}"
        else versionBase;
      # The website and its downloads, which are cross-compiled on x86-64.
      site = import ./nix/site.nix {
        inherit self;
        inherit version;
        pkgs = import nixpkgs { system = "x86_64-linux"; };
        packages = self.packages.x86_64-linux;
      };
    in {
      packages = eachSystem (system:
        let
          pkgs = import nixpkgs { inherit system; };
          # blast.c is Mark Adler's PKWARE DCL decompressor (its own
          # license, kept in the source). The archive itself stays outside
          # the Nix store; the script reads it at runtime.
          jf2ExtractShr = pkgs.stdenv.mkDerivation {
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
            meta = {
              description = "Extract files from JetFighter II v1.05wp _f2.shr archives";
              mainProgram = "jf2-extract-shr";
            };
          };
          # Game files stay outside the Nix store.
          jf1Dosbox = pkgs.writeShellApplication {
            name = "jf1-dosbox";
            runtimeInputs = [
              pkgs.dosbox-x
              pkgs.coreutils
              pkgs.findutils
            ];
            text = builtins.readFile ./tools/jf1-dosbox.sh;
            meta.description = "Run JetFighter I in DOSBox-X";
          };
          # Disk images and the v1.05wp archive stay outside the Nix store.
          jf2Dosbox = pkgs.writeShellApplication {
            name = "jf2-dosbox";
            runtimeInputs = [
              pkgs.dosbox-x
              pkgs._7zz
              pkgs.mtools
              pkgs.coreutils
              jf2ExtractShr
            ];
            text = ''
              export JETFIGHTER_PROG=jf2-dosbox
              exec ${pkgs.bash}/bin/bash ${self}/tools/jetfighter.sh "$@"
            '';
            meta.description = "Unpack JetFighter II and run it in DOSBox-X";
          };
          # CD images and game files stay outside the Nix store.
          jf3Dosbox = pkgs.writeShellApplication {
            name = "jf3-dosbox";
            runtimeInputs = [
              pkgs.dosbox-x
              pkgs.coreutils
              pkgs.findutils
            ];
            text = builtins.readFile ./tools/jf3-dosbox.sh;
            meta.description = "Run JetFighter III in DOSBox-X";
          };
          unpackJetfighter3 = pkgs.writeShellApplication {
            name = "unpack-jetfighter3";
            runtimeInputs = [ pkgs._7zz pkgs.bchunk pkgs.coreutils pkgs.diffutils pkgs.findutils ];
            text = builtins.readFile ./tools/unpack-jetfighter3.sh;
            meta.description = "Unpack the CD images of JetFighter III or Full Burn";
          };
          unpackJetfighter4 = pkgs.writeShellApplication {
            name = "unpack-jetfighter4";
            runtimeInputs = [ pkgs._7zz pkgs.bchunk pkgs.coreutils pkgs.gnused pkgs.unshield ];
            text = builtins.readFile ./tools/unpack-jetfighter4.sh;
            meta.description = "Unpack the CD images of JetFighter IV";
          };
          # A Windows game, which the port cannot run.
          jf4Wine = pkgs.writeShellApplication {
            name = "jf4-wine";
            runtimeInputs = [ pkgs.wineWow64Packages.stable pkgs.gamescope pkgs.bash pkgs.coreutils pkgs.gnused pkgs.procps ];
            text = builtins.readFile ./tools/jf4-wine.sh;
            meta.description = "Run JetFighter IV in Wine";
          };
          # Only what the programs are made of, so that a change to the
          # documentation builds none of them again.
          source = pkgs.lib.fileset.toSource {
            root = ./.;
            fileset = pkgs.lib.fileset.unions [
              ./CMakeLists.txt
              ./VERSION
              ./mk/wasm/shell.html
              ./mk/windows
              ./src
              ./tests
              ./third_party
            ];
          };
          notices = import ./nix/notices.nix { inherit pkgs; };
          win = import ./nix/windows.nix { inherit pkgs version source notices; };
          r36s = import ./nix/r36s.nix { inherit pkgs version source notices; };
          wasm = import ./nix/wasm.nix {
            inherit pkgs version source;
            sdlSrc = pkgs.sdl3.src;
            sdlVersion = pkgs.sdl3.version;
          };
          # Runs the original JetFighter I, II and III program files on its own
          # CPU (with DPMI for JetFighter III), with SDL3 and OpenGL in place of DOS
          # and the PC hardware. Game files are a runtime argument.
          launcher = import ./nix/launcher.nix { inherit pkgs; game = "jetfighter123"; };
          jetfighter123 = pkgs.stdenv.mkDerivation {
            pname = "jetfighter123";
            inherit version;
            src = source;
            cmakeFlags = [ "-DPROJECT_VERSION_FULL=${version}" ];
            nativeBuildInputs = [ pkgs.cmake ];
            buildInputs = [ pkgs.sdl3 pkgs.zlib pkgs.openxr-loader pkgs.openvr ];
            # SteamVR's runtime loads these by name and does not know the
            # store; src/vr_headset.cpp loads them first.
            postInstall = launcher.install;
            postFixup = ''
              patchelf --add-rpath ${pkgs.lib.makeLibraryPath vrLibraries.${system}} \
                "$out/bin/jetfighter123"
            '';
            doCheck = true;
            meta = {
              description = "Linux port of JetFighter I, II and III";
              mainProgram = "jetfighter123";
            };
          };
        in {
          default = jetfighter123;
          jetfighter123 = jetfighter123;
          jf1-dosbox = jf1Dosbox;
          jf2-dosbox = jf2Dosbox;
          jf2-extract-shr = jf2ExtractShr;
          jf3-dosbox = jf3Dosbox;
          unpack-jetfighter3 = unpackJetfighter3;
          unpack-jetfighter4 = unpackJetfighter4;
        } // nixpkgs.lib.optionalAttrs (system == "x86_64-linux") {
          jf4-wine = jf4Wine;
          # The builds for other systems.
          jetfighter123-win64 = win.win64;
          jetfighter123-win64-zip = win.win64Zip;
          jetfighter123-win64-wine = win.wine;
          jetfighter123-r36s = r36s.r36s;
          jetfighter123-r36s-portmaster = r36s.portmaster;
          jetfighter123-r36s-portmaster-zip = r36s.portmasterZip;
          jetfighter123-wasm = wasm.gameWasm;
          jetfighter123-wasm-serve = wasm.serve;
        } // nixpkgs.lib.optionalAttrs (system == "x86_64-linux") site.packages);

      apps = eachSystem (system: {
        default = {
          type = "app";
          program = "${self.packages.${system}.jetfighter123}/bin/jetfighter123";
          meta.description = "Run JetFighter I, II or III";
        };
        jetfighter123 = {
          type = "app";
          program = "${self.packages.${system}.jetfighter123}/bin/jetfighter123";
          meta.description = "Run JetFighter I, II or III";
        };
        jetfighter-viewer = {
          type = "app";
          program = "${self.packages.${system}.jetfighter123}/bin/jetfighter-viewer";
          meta.description = "Show the 3D models and terrain of JetFighter II or III";
        };
        jf1-dosbox = {
          type = "app";
          program = "${self.packages.${system}.jf1-dosbox}/bin/jf1-dosbox";
          meta.description = "Run JetFighter I in DOSBox-X";
        };
        jf2-dosbox = {
          type = "app";
          program = "${self.packages.${system}.jf2-dosbox}/bin/jf2-dosbox";
          meta.description = "Unpack JetFighter II and run it in DOSBox-X";
        };
        jf3-dosbox = {
          type = "app";
          program = "${self.packages.${system}.jf3-dosbox}/bin/jf3-dosbox";
          meta.description = "Run JetFighter III in DOSBox-X";
        };
        unpack-jetfighter3 = {
          type = "app";
          program = "${self.packages.${system}.unpack-jetfighter3}/bin/unpack-jetfighter3";
          meta.description = "Unpack the CD images of JetFighter III or Full Burn";
        };
        unpack-jetfighter4 = {
          type = "app";
          program = "${self.packages.${system}.unpack-jetfighter4}/bin/unpack-jetfighter4";
          meta.description = "Unpack the CD images of JetFighter IV";
        };
      } // nixpkgs.lib.optionalAttrs (system == "x86_64-linux") {
        jf4-wine = {
          type = "app";
          program = "${self.packages.${system}.jf4-wine}/bin/jf4-wine";
          meta.description = "Run JetFighter IV in Wine";
        };
        jetfighter123-win64 = {
          type = "app";
          program = nixpkgs.lib.getExe self.packages.${system}.jetfighter123-win64-wine;
          meta.description = "Run the Windows build under Wine";
        };
        jetfighter123-wasm = {
          type = "app";
          program = nixpkgs.lib.getExe self.packages.${system}.jetfighter123-wasm-serve;
          meta.description = "Serve the WebAssembly build and open it in a browser";
        };
      } // nixpkgs.lib.optionalAttrs (system == "x86_64-linux") site.apps);

      checks = eachSystem (system:
        let
          pkgs = import nixpkgs { inherit system; };
          jf1Launcher = self.packages.${system}.jf1-dosbox;
          launcher = self.packages.${system}.jf2-dosbox;
          jf3Launcher = self.packages.${system}.jf3-dosbox;
          extractShr = self.packages.${system}.jf2-extract-shr;
        in import ./nix/checks.nix {
          inherit pkgs self version;
          programs = { jetfighter123 = self.packages.${system}.jetfighter123; };
        } // {
          jf1-dosbox = jf1Launcher;
          jf2-dosbox = launcher;
          jf3-dosbox = jf3Launcher;
          # Building the port also runs its machine, model, JetFighter III, motion and VR tests.
          jetfighter123 = self.packages.${system}.jetfighter123;
          jf1-help = pkgs.runCommand "jf1-dosbox-help" {
            nativeBuildInputs = [ jf1Launcher ];
          } ''
            jf1-dosbox --help > "$out"
            grep -q 'Run JetFighter I in DOSBox-X' "$out"
          '';
          jf1-missing-dir = pkgs.runCommand "jf1-dosbox-missing-dir" {
            nativeBuildInputs = [ jf1Launcher ];
          } ''
            if jf1-dosbox --dir /no/such/jetfighter1; then
              echo 'expected a missing game directory to fail' >&2
              exit 1
            fi
            touch "$out"
          '';
          jf3-help = pkgs.runCommand "jf3-dosbox-help" {
            nativeBuildInputs = [ jf3Launcher ];
          } ''
            jf3-dosbox --help > "$out"
            grep -q 'Run JetFighter III in DOSBox-X' "$out"
          '';
          jf3-missing-cd = pkgs.runCommand "jf3-dosbox-missing-cd" {
            nativeBuildInputs = [ jf3Launcher ];
          } ''
            if jf3-dosbox --cd /no/such/jf3.iso; then
              echo 'expected a missing CD image to fail' >&2
              exit 1
            fi
            touch "$out"
          '';
          help = pkgs.runCommand "jf2-dosbox-help" {
            nativeBuildInputs = [ launcher ];
          } ''
            jf2-dosbox --help > "$out"
            grep -q 'Run JetFighter II in DOSBox-X' "$out"
            grep -q 'v1.05wp' "$out"
          '';
          missing-disks = pkgs.runCommand "jf2-dosbox-missing-disks" {
            nativeBuildInputs = [ launcher ];
          } ''
            if jf2-dosbox --disks /no/such/jetfighter-disks; then
              echo 'expected a missing disk directory to fail' >&2
              exit 1
            fi
            touch "$out"
          '';
          missing-shr = pkgs.runCommand "jf2-dosbox-missing-shr" {
            nativeBuildInputs = [ launcher ];
          } ''
            if jf2-dosbox --source v105 --shr /no/such/jf2.shr; then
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
        } // nixpkgs.lib.optionalAttrs (system == "x86_64-linux") {
          jf4-help = pkgs.runCommand "jf4-wine-help" {
            nativeBuildInputs = [ self.packages.${system}.jf4-wine ];
          } ''
            jf4-wine --help > "$out"
            grep -q 'Run JetFighter IV: Fortress America in Wine' "$out"
          '';
          jf4-missing-dir = pkgs.runCommand "jf4-wine-missing-dir" {
            nativeBuildInputs = [ self.packages.${system}.jf4-wine ];
          } ''
            if jf4-wine /no/such/jf4; then
              echo 'expected a missing game directory to fail' >&2
              exit 1
            fi
            touch "$out"
          '';
          inherit (self.packages.${system}) jetfighter123-win64-zip jetfighter123-r36s-portmaster-zip
            jetfighter123-wasm;
        });

      devShells = eachSystem (system:
        let
          pkgs = import nixpkgs { inherit system; };
          dev = import ./nix/dev-commands.nix {
            inherit pkgs;
            game = "jetfighter123";
            libraries = vrLibraries.${system};
          };
        in {
          # For tests/cpu.sh, which compares src/cpu.c with Unicorn.
          unicorn = pkgs.mkShell {
            packages = [ pkgs.pkg-config pkgs.unicorn ];
          };
        } // nixpkgs.lib.optionalAttrs (system == "x86_64-linux") {
          # For tests/jit.sh, which compares src/jit.c with src/cpu.c.
          arm = pkgs.mkShellNoCC {
            packages = [ pkgs.qemu-user ];
            CC = "${pkgs.pkgsCross.aarch64-multiplatform-musl.stdenv.cc}/bin/aarch64-unknown-linux-musl-cc";
            RUN = "qemu-aarch64";
          };
        } // {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.jetfighter123 ];
            packages = dev.packages ++ [
              pkgs.nasm
              pkgs.dosbox-x
              pkgs._7zz
              pkgs.mtools
              pkgs.python3
              self.packages.${system}.jf1-dosbox
              self.packages.${system}.jf2-extract-shr
              self.packages.${system}.jf2-dosbox
              self.packages.${system}.jf3-dosbox
              self.packages.${system}.unpack-jetfighter3
              self.packages.${system}.unpack-jetfighter4
            ] ++ pkgs.lib.optional (system == "x86_64-linux") self.packages.${system}.jf4-wine;
            shellHook = ''
              ${dev.shellHook}
              case $- in
                *i*)
                  printf '%s\n' \
                    'JetFighter I, II and III' \
                    '========================' \
                    '  jetfighter123-build                  Build; ctest --test-dir "$JETFIGHTER123_BUILD_DIR" tests' \
                    '  jetfighter123-run-gdb <game-dir>     Build and run in the debugger' \
                    '  jetfighter123-run <game-dir>         (local/jf2-105, ../jetfighter, local/jf3-cd, local/jffb)' \
                    '  $JETFIGHTER123_BUILD_DIR/jetfighter-viewer <game-dir>   (local/jf2-105, local/jf3-cd, local/jffb)' \
                    '  jf1-dosbox                           JetFighter I in DOSBox-X' \
                    '  jf2-dosbox                           JetFighter II v1.05wp in DOSBox-X' \
                    '  jf2-dosbox --install-only            Unpack JetFighter II without DOSBox-X' \
                    '  jf2-dosbox --source floppy           JetFighter II 1991 disk images' \
                    '  jf3-dosbox                           JetFighter III in DOSBox-X' \
                    '  unpack-jetfighter3 IMAGE... DIR      Unpack JetFighter III, or the 4 CDs of Full Burn' \
                    '  unpack-jetfighter4 IMAGE... DIR      Unpack JetFighter IV' \
                    '  jf4-wine                             JetFighter IV in Wine (x86-64)' \
                    '  jf1-dosbox --help | jf2-dosbox --help | jf3-dosbox --help' \
                    'v1.05wp defaults to ../JetFighter-II-Advanced-Tactical-Fighter_DOS_EN/jetfighter-ii/_f2.shr' \
                    'and installs into ./local/jf2-105. Floppy images default to ../002753_jet_fighter_2' \
                    'and install into ./local/jf2. Neither is committed. See README.md and docs/.'
                  ;;
              esac
            '';
          };
        });
    };
}
