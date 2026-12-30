#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# cpu.sh [ROUNDS]: compares src/cpu.c with Unicorn on random instructions. Run
# it in `nix develop .#unicorn`.
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags=(-O2 -std=gnu17 -Wall -Wextra -Isrc)
cc -o "$out/interpreter" tests/cpu_test.c src/cpu.c "${flags[@]}" -lm &
# shellcheck disable=SC2046
cc -DWITH_UNICORN -o "$out/unicorn" tests/cpu_test.c "${flags[@]}" \
  $(pkg-config --cflags --libs unicorn) &
wait
# All at the same time.
for mode in flat real segments; do
  for cpu in unicorn interpreter; do
    timeout 60 "$out/$cpu" "$mode" "${1:-100}" > "$out/$cpu.$mode" &
  done
done
wait
failed=0
for mode in flat real segments; do
  if ! diff "$out/unicorn.$mode" "$out/interpreter.$mode" > "$out/diff"; then
    failed=1
    echo "$mode: $(grep -c '^<' "$out/diff") differences"
    # One example of each form.
    awk '/^[<>]/ && n[$1 $2]++ < 1' "$out/diff" | sort -k2,2 -k1,1 | head -"${LINES_SHOWN:-60}"
  fi
done
[ $failed = 0 ] && echo "$(cat "$out"/unicorn.* | wc -l) instructions agree"
exit $failed
