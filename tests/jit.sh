#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# jit.sh [ROUNDS]: compares the translator (src/jit.c) with the interpreter on random
# instructions and sequences of them. On other computers than 64-bit ARM, CC has to be
# a compiler for that and RUN an emulator, as in `nix develop .#arm`.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
${CC:-cc} -DJF2_JIT -o "$out/test" tests/cpu_test.c src/cpu.c src/jit.c -O2 -std=gnu17 \
  -Wall -Wextra -Isrc -static -lm
cases=()
for mode in flat real segments; do
  for length in 1 2 3 6 16 40; do
    cases+=("$mode $length")
  done
done
# The interpreter is the same program without the translator.
run() {
  read -r mode length <<< "$1"
  name="$out/$mode.$length"
  # shellcheck disable=SC2086
  JETFIGHTER_NO_JIT=1 $RUN "$out/test" "$mode" "$ROUNDS" "$length" "$length" > "$name.interpreter" ||
    echo "failed: $?" >> "$name.interpreter"
  # shellcheck disable=SC2086
  $RUN "$out/test" "$mode" "$ROUNDS" "$length" "$length" > "$name.jit" || echo "failed: $?" >> "$name.jit"
}
export -f run
export out RUN="${RUN:-}" ROUNDS="${1:-10}"
printf '%s\n' "${cases[@]}" | xargs -d '\n' -P "$(nproc)" -I{} bash -c 'run "$1"' _ {}
failed=0
for case in "${cases[@]}"; do
  name="$out/${case/ /.}"
  if ! diff "$name.interpreter" "$name.jit" > "$out/diff"; then
    failed=1
    echo "$case: $(grep -c '^<' "$out/diff") differences"
    awk '/^[<>]/ && n[$1 $2]++ < 2' "$out/diff" | sort -k2,2 -k3,3 -k1,1 | head -"${LINES_SHOWN:-20}"
  fi
done
[ $failed = 0 ] && echo "$(cat "$out"/*.jit | wc -l) cases agree"
exit $failed
