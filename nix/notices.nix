# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# The licenses of what the downloads contain, as a folder.

{ pkgs }:

let
  # name, where it comes from, files of its source
  parts = [
    { name = "Nuked-OPL3"; url = "https://github.com/nukeykt/Nuked-OPL3"; src = ../third_party/nuked-opl3; files = [ "LICENSE" ]; }
    { name = "SDL3"; url = "https://libsdl.org"; src = pkgs.sdl3.src; files = [ "LICENSE.txt" ]; }
    { name = "zlib"; url = "https://zlib.net"; src = pkgs.srcOnly pkgs.zlib; files = [ "LICENSE" ]; }
    { name = "Fira Sans"; url = "https://github.com/mozilla/Fira"; src = ../third_party/fira-sans; files = [ "LICENSE" ]; }
    { name = "OpenXR loader"; url = "https://github.com/KhronosGroup/OpenXR-SDK-Source"; src = pkgs.openxr-loader.src; files = [ "LICENSE" "COPYING.adoc" ]; }
  ];
in pkgs.runCommand "jetfighter123-notices" { } ''
  mkdir -p $out
  echo "This download contains, depending on the platform:" > $out/README.txt
  ${pkgs.lib.concatMapStrings (p: ''
    echo "- ${p.name}, ${p.url}" >> $out/README.txt
    for file in ${toString p.files}; do
      cp "${p.src}/$file" "$out/${builtins.replaceStrings [ " " ] [ "-" ] p.name}-$(basename "$file" .txt).txt"
    done
  '') parts}
  echo >> $out/README.txt
  echo "Their licenses are in this folder. nix/ in the source of JetFighter123" >> $out/README.txt
  echo "tells how each was built." >> $out/README.txt
  chmod -R u+w $out
''
