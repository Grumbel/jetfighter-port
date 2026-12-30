# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# The website (https://jetfighter123.github.io, sources in website/) and the
# downloads it serves. jetfighter123/jetfighter123.github.io only deploys; it does not
# hold the page.
#
#   nix build .#release-<target>   one target's assets + <target>.json
#                                  (win64, r36s, wasm)
#   nix build .#site               the whole site, every build from this tree
#   nix run .#site-serve [DIR]     serve DIR (default: .#site) on 127.0.0.1
#   nix run .#site-from-release -- OUT
#                                  the deployed site: downloads from the
#                                  `continuous` release (else the live site)
#   nix run .#publish-build -- TAG TARGET DIR
#                                  CI: put DIR (= .#release-TARGET) on TAG
#
# CI (.github/workflows/artifacts.yml) builds each release-<target> on its
# own. A failed target is not uploaded, so the previous assets stay.

{ pkgs, self, version, packages }:
let
  lib = pkgs.lib;
  website = lib.cleanSource ../website;
  lastModified = self.lastModified or 1;

  # Asset names carry the version. `+` is not safe in a GitHub asset name.
  # <target>.json names the file; fetch-builds.sh and assemble.sh read it.
  # PortMaster installs the R36S zip under the name its port.json gives.
  fileVersion = lib.replaceStrings [ "+" ] [ "-" ] version;
  files = {
    win64 = "jetfighter123-${fileVersion}-windows-x86_64.zip";
    r36s = "jetfighter123.zip";
    wasm = "jetfighter123-${fileVersion}-wasm32.tar.gz";
  };

  metaJson = target: pkgs.writeText "${target}.json" (builtins.toJSON {
    inherit target version lastModified;
    file = files.${target};
    rev = self.rev or self.dirtyRev or "";
    revCount = self.revCount or 0;
  });

  release = target: install: pkgs.runCommand "jetfighter123-release-${target}" {
    nativeBuildInputs = [ pkgs.gnutar pkgs.gzip ];
  } ''
    mkdir $out
    file=$out/${files.${target}}
    ${install}
    cp ${metaJson target} $out/${target}.json
  '';

  releases = {
    win64 = release "win64" ''
      cp ${packages.jetfighter123-win64-zip}/*.zip "$file"
    '';
    r36s = release "r36s" ''
      cp ${packages.jetfighter123-r36s-portmaster-zip}/jetfighter123.zip "$file"
    '';
    # The browser edition is a directory; the release keeps it as one file.
    wasm = release "wasm" ''
      tar -C ${packages.jetfighter123-wasm} --sort=name --mtime=@${toString lastModified} \
        --owner=0 --group=0 --numeric-owner --mode=u+w -ch . | gzip -9n > "$file"
    '';
  };

  # The layout fetch-builds.sh produces, from the release assets above.
  siteBuilds = pkgs.runCommand "jetfighter123-site-builds" {
    nativeBuildInputs = [ pkgs.gnutar pkgs.gzip ];
  } ''
    mkdir -p $out/versions $out/wasm
    ${lib.concatMapStrings (t: ''
      cp ${releases.${t}}/${t}.json $out/versions/
    '') (lib.attrNames releases)}
    cp ${releases.win64}/${files.win64} $out/
    cp ${releases.r36s}/${files.r36s} $out/
    tar -C $out/wasm -xzf ${releases.wasm}/${files.wasm}
  '';

  site = pkgs.runCommand "jetfighter123-site-${fileVersion}" {
    nativeBuildInputs = [ pkgs.jq ];
  } ''
    bash ${website}/assemble.sh ${siteBuilds} $out
  '';

  app = name: runtimeInputs: text: description: {
    type = "app";
    program = lib.getExe (pkgs.writeShellApplication { inherit name runtimeInputs text; });
    meta.description = description;
  };
in {
  packages = { inherit site; site-builds = siteBuilds; }
    // lib.mapAttrs' (t: drv: lib.nameValuePair "release-${t}" drv) releases;

  apps = {
    site-from-release = app "jetfighter123-site-from-release"
      [ pkgs.curl pkgs.jq pkgs.gnutar pkgs.gzip pkgs.coreutils ] ''
        out=''${1:?usage: site-from-release OUT}
        builds=$(mktemp -d)
        trap 'rm -rf "$builds"' EXIT
        bash ${website}/fetch-builds.sh "$builds"
        bash ${website}/assemble.sh "$builds" "$out"
      '' "Assemble the website from the latest release builds";

    site-serve = app "jetfighter123-site-serve" [ pkgs.python3 ] ''
      dir=''${1:-${site}}
      port=''${JETFIGHTER_SITE_PORT:-8765}
      echo "Serving $dir at http://127.0.0.1:$port/  (Ctrl-C to stop)"
      exec python3 -m http.server "$port" --bind 127.0.0.1 --directory "$dir"
    '' "Serve the website locally";

    publish-build = app "jetfighter123-publish-build"
      [ pkgs.gh pkgs.curl pkgs.jq pkgs.gawk pkgs.coreutils ] ''
        exec bash ${website}/publish-build.sh "$@"
      '' "Replace one target's assets on a GitHub release (CI)";
  };
}
