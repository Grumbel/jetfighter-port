# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# The WebAssembly build: the program compiled with Emscripten into a web page
# (index.html, jetfighter123.js, jetfighter123.wasm). SDL3 and zlib are built from
# source so nothing is downloaded during the build. The page asks for the game; it is
# not part of the package. Drawing is WebGL 2, which is OpenGL ES 3.0. There are
# no threads, so any web server will do.
#
#   nix build .#jetfighter123-wasm   the site, in result/
#   nix run .#jetfighter123-wasm     serve it locally and open a browser

{ pkgs
, version
, source
, sdlSrc
, sdlVersion
}:

let
  emscripten = pkgs.emscripten;

  # Emscripten writes to its cache; start from the prebuilt one in the
  # store (libc, libc++ ...) instead of building those again.
  setupEmCache = name: ''
    export EM_CACHE="$TMPDIR/emcache-${name}"
    cp -r ${emscripten}/share/emscripten/cache "$EM_CACHE"
    chmod -R u+w "$EM_CACHE"
  '';

  # Static SDL3 and zlib for wasm32.
  sdl3Wasm = pkgs.stdenv.mkDerivation {
    pname = "sdl3-wasm";
    version = sdlVersion;
    dontUnpack = true;
    dontConfigure = true;
    dontUseCmakeConfigure = true;
    nativeBuildInputs = [ emscripten pkgs.cmake pkgs.python3 ];
    env.SDL_SRC = "${sdlSrc}";
    env.ZLIB_SRC = "${pkgs.srcOnly pkgs.zlib}";
    buildPhase = ''
      runHook preBuild
      ${setupEmCache "sdl3"}
      PREFIX=$PWD/prefix bash ${../mk/wasm/scripts/build-libraries.sh}
      runHook postBuild
    '';
    installPhase = ''
      runHook preInstall
      mkdir -p $out
      cp -a prefix/. $out/
      runHook postInstall
    '';
    dontStrip = true; # the host's strip does not know wasm objects
    meta = {
      description = "Static SDL3 and zlib for wasm32-emscripten";
      license = pkgs.lib.licenses.zlib;
      platforms = pkgs.lib.platforms.linux;
    };
  };

  gameWasm = pkgs.stdenv.mkDerivation {
    pname = "jetfighter123-wasm";
    inherit version;
    src = source;
    dontConfigure = true;
    dontUseCmakeConfigure = true;
    nativeBuildInputs = [ emscripten pkgs.cmake pkgs.python3 ];
    buildPhase = ''
      runHook preBuild
      ${setupEmCache "jetfighter123"}
      emcmake cmake -S . -B build \
        -DPROJECT_VERSION_FULL='${version}' \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_TESTING=OFF \
        -DCMAKE_INSTALL_PREFIX=$out \
        -DSDL3_INCLUDE_DIRS=${sdl3Wasm}/include \
        -DSDL3_LIBRARIES=${sdl3Wasm}/lib/libSDL3.a \
        -DZLIB_INCLUDE_DIRS=${sdl3Wasm}/include \
        -DZLIB_LIBRARIES=${sdl3Wasm}/lib/libz.a
      cmake --build build --parallel ''${NIX_BUILD_CORES:-1}
      runHook postBuild
    '';
    installPhase = ''
      runHook preInstall
      cmake --install build
      cp --no-preserve=mode ${../data/icons/jetfighter123-64.png} $out/icon.png
      runHook postInstall
    '';
    dontStrip = true;
    meta = {
      description = "JetFighter123 as a web page (WebAssembly)";
      platforms = pkgs.lib.platforms.linux;
    };
  };

  serve = pkgs.writeShellApplication {
    name = "jetfighter123-wasm-serve";
    runtimeInputs = [ pkgs.python3 pkgs.xdg-utils ];
    text = ''
      export PKG=${gameWasm}
      exec bash ${../mk/wasm/scripts/serve.sh} "$@"
    '';
    meta.description = "Serve the WebAssembly build of JetFighter123 and open it in a browser";
  };

in {
  inherit sdl3Wasm gameWasm serve;
}
