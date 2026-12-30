# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# 64-bit Windows, cross-compiled with MinGW. SDL3 is nixpkgs' own,
# with desktop OpenGL turned back on. Every DLL that the program
# imports is copied from the build's own outputs, except those of Windows.
#
#   nix build .#jetfighter123-win64       the folder
#   nix build .#jetfighter123-win64-zip   jetfighter123-<version>-win64.zip
#   nix run .#jetfighter123-win64         that folder under Wine, in a temporary prefix

{ pkgs
, version # of the program
, packageVersion ? version # of what is shipped, with the commit
, source
, notices
}:

let
  lib = pkgs.lib;
  crossPkgs = pkgs.pkgsCross.mingwW64;
  cc = crossPkgs.stdenv.cc;

  # nixpkgs turns OpenGL off for MinGW: openglSupport follows libGL, and
  # libGL is not a Windows library. SDL is then built with the EGL entry
  # points only, and a desktop context fails with "SDL not configured with
  # OpenGL/WGL support". The native view needs WGL. It loads opengl32.dll at
  # run time, so this does not link another library.
  sdl3 = crossPkgs.sdl3.overrideAttrs (old: {
    cmakeFlags = map (flag:
      if lib.hasPrefix "-DSDL_OPENGL" flag then lib.cmakeBool "SDL_OPENGL" true else flag
    ) old.cmakeFlags;
  });

  # nixpkgs' openxr-loader marks itself Linux/Darwin only, so build the same
  # source for MinGW directly.
  openxrLoader = crossPkgs.stdenv.mkDerivation {
    pname = "openxr-loader-win64";
    inherit (pkgs.openxr-loader) version src;
    nativeBuildInputs = [ pkgs.cmake pkgs.python3 ];
    # MinGW's winapifamily.h omits WINAPI_PARTITION_SYSTEM, which trips
    # OpenXR's -Werror=undef in src/common/xr_dependencies.h.
    env.NIX_CFLAGS_COMPILE = "-DWINAPI_PARTITION_SYSTEM=0";
    env.LDFLAGS = "-static-libgcc -static-libstdc++";
    postPatch = ''
      substituteInPlace src/loader/openxr.pc.in \
        --replace-fail '$'{exec_prefix}/@CMAKE_INSTALL_LIBDIR@ @CMAKE_INSTALL_FULL_LIBDIR@
    '';
    cmakeFlags = [
      "-DCMAKE_BUILD_TYPE=Release"
      "-DBUILD_TESTS=OFF"
      "-DBUILD_CONFORMANCE_TESTS=OFF"
      "-DBUILD_API_LAYERS=OFF"
      "-DDYNAMIC_LOADER=ON"
    ];
  };

  game = crossPkgs.stdenv.mkDerivation {
    pname = "jetfighter123-win64-build";
    inherit version;
    src = source;
    nativeBuildInputs = [ pkgs.cmake ];
    buildInputs = [ sdl3 crossPkgs.zlib crossPkgs.windows.mcfgthreads openxrLoader ];
    cmakeFlags = [
      "-DCMAKE_BUILD_TYPE=Release"
      "-DBUILD_TESTING=OFF"
      "-DJF2_WITH_OPENXR=ON"
      "-DOpenXR_DIR=${openxrLoader}/cmake"
      "-DSDL3_DIR=${sdl3.dev}/lib/cmake/SDL3"
    ];
  };

  # The folder to ship: the program, the DLLs it imports, the licence, a note.
  win64 = pkgs.runCommand "jetfighter123-win64-${packageVersion}" { } ''
    mkdir -p $out
    cp ${game}/bin/jetfighter123.exe $out/
    objdump=${cc}/bin/${cc.targetPrefix}objdump
    # SDL3.dll is in sdl3's "out" output; the default output is "lib".
    roots="${sdl3.out} ${sdl3.dev} ${crossPkgs.zlib} ${crossPkgs.windows.mcfgthreads} ${openxrLoader} ${cc.cc.lib} ${cc.cc}"
    system_dll() {
      local n
      n=$(printf '%s' "$1" | tr '[:upper:]' '[:lower:]')
      case "$n" in
        kernel32.dll|user32.dll|gdi32.dll|advapi32.dll|shell32.dll|ole32.dll|oleaut32.dll|imm32.dll|winmm.dll|ws2_32.dll|version.dll|setupapi.dll|comctl32.dll|comdlg32.dll|shlwapi.dll|ucrtbase.dll|ntdll.dll|rpcrt4.dll|crypt32.dll|iphlpapi.dll|dwmapi.dll|opengl32.dll|glu32.dll|msvcrt.dll|userenv.dll|authz.dll|wldap32.dll|normaliz.dll|cfgmgr32.dll|bcrypt.dll|hid.dll|dinput8.dll|xinput1_4.dll|xinput1_3.dll|xinput9_1_0.dll|winhttp.dll|oleacc.dll|usp10.dll|uxtheme.dll|mpr.dll|netapi32.dll|psapi.dll|powrprof.dll|msimg32.dll|gdiplus.dll|d3d9.dll|d3d11.dll|dxgi.dll|dxva2.dll|dsound.dll|dinput.dll|winspool.drv|combase.dll|propsys.dll|shcore.dll|windows.storage.dll|kernelbase.dll|sechost.dll|bcryptprimitives.dll|cryptbase.dll|sspicli.dll|profapi.dll|nsi.dll|dnsapi.dll|mswsock.dll|wsock32.dll|avrt.dll|mmdevapi.dll|mfplat.dll|mf.dll|mfreadwrite.dll|gameinput.dll|api-ms-*|ext-ms-*)
          return 0 ;;
      esac
      return 1
    }
    find_dll() {
      local name="$1" root hit
      for root in $roots; do
        [ -d "$root" ] || continue
        hit=$(find "$root" -iname "$name" -type f -print -quit)
        if [ -n "$hit" ]; then printf '%s\n' "$hit"; return 0; fi
      done
      return 1
    }
    seen=" "
    copy_imports() {
      local file="$1" dll path
      while read -r dll; do
        [ -n "$dll" ] || continue
        case "$seen" in *" $dll "*) continue ;; esac
        seen="$seen$dll "
        system_dll "$dll" && continue
        path=$(find_dll "$dll") || {
          echo "jetfighter123: the Windows build imports $dll, which is not in the MinGW outputs" >&2
          exit 1
        }
        cp "$path" "$out/$(basename "$path")"
        copy_imports "$path"
      done < <("$objdump" -p "$file" | awk '/DLL Name/{print $3}')
    }
    copy_imports $out/jetfighter123.exe
    cp ${../LICENSE} $out/COPYING.txt
    cp -r ${notices} $out/licenses
    cat > $out/README.txt <<EOF
    JetFighter123 ${packageVersion}
    Runs JetFighter, JetFighter II, JetFighter III and JetFighter: Full
    Burn, the original DOS programs. The games are not included.

    Copy the folder of a game, the one with JF.EXE, JF2.EXE or JF3.EXE in
    it, into this folder and start jetfighter123.exe. With several games it
    asks which one to play. JetFighter III needs the files of its CD, and
    Full Burn a folder with those of its CDs in CD1 to CD4. A folder can
    also be dragged onto jetfighter123.exe, or given on the command line.

    F12, or both sticks of a gamepad pressed, opens the menu: savestates,
    new or original graphics, a VR headset (OpenXR), full screen.
    Alt+F12 switches the graphics, and Alt+Enter full screen. Ctrl+F12 is
    F12 for the game. jetfighter123.exe --help lists all options.

    What the games write and the savestates are kept in
    %LOCALAPPDATA%\jetfighter123. The folder of a game is never changed.

    Windows 10 (1903) or newer. The new graphics and VR need OpenGL 3.3.

    JetFighter123 is licensed under GPL-3.0-or-later, see COPYING.txt.
    The licenses of the libraries are in the folder licenses.
    EOF
    sed -i 's/^    //; s/$/\r/' $out/README.txt
  '';

  win64Zip = pkgs.runCommand "jetfighter123-${packageVersion}-win64.zip" { nativeBuildInputs = [ pkgs.zip ]; } ''
    mkdir -p $out
    work=$(mktemp -d)
    cp -r --no-preserve=mode ${win64} "$work/jetfighter123-${packageVersion}-win64"
    cd "$work"
    zip -r -9 $out/jetfighter123-${packageVersion}-win64.zip jetfighter123-${packageVersion}-win64
  '';

  # Run the folder under Wine without touching ~/.wine. The caller's
  # directory stays current, so a game there is found. A path that
  # exists is turned into a Windows path; Wine does not do that itself.
  wine = pkgs.writeShellApplication {
    name = "jetfighter123-win64";
    runtimeInputs = [ pkgs.wineWow64Packages.stable pkgs.coreutils ];
    text = ''
      saved_debug="''${WINEDEBUG-}"
      unset WINEPREFIX WINEARCH WINEDLLOVERRIDES WINEDEBUG WINELOADER WINESERVER WINEDLLPATH
      WINEPREFIX="$(mktemp -d)"
      export WINEPREFIX
      export WINEARCH=win64
      export WINEDLLOVERRIDES="mscoree,mshtml="
      # Device setup prints a screen of fixme lines. Keep the caller's
      # WINEDEBUG when they set one.
      if [ -n "$saved_debug" ]; then export WINEDEBUG="$saved_debug"; else export WINEDEBUG=-all; fi
      cleanup() {
        wineserver -k >/dev/null 2>&1 || true
        wineserver -w >/dev/null 2>&1 || true
        rm -rf "$WINEPREFIX"
      }
      trap cleanup EXIT
      wineboot --init >/dev/null 2>&1 || true
      wineserver -w >/dev/null 2>&1 || true
      args=()
      for a in "$@"; do
        if [ -e "$a" ]; then
          winpath="$(winepath -w "$a")"
          args+=("$winpath")
        else
          args+=("$a")
        fi
      done
      wine ${win64}/jetfighter123.exe "''${args[@]}"
    '';
    meta.description = "Run the Windows build of JetFighter123 under Wine";
  };

in {
  inherit win64 win64Zip wine;
}
