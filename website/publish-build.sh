#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# publish-build.sh TAG TARGET DIR      (nix run .#publish-build -- …)
#
# Replace TARGET's assets on the rolling GitHub release TAG with the files
# in DIR, the output of `nix build .#release-TARGET`: the download plus
# TARGET.json (version, rev, revCount, lastModified). Every other target is
# left alone; a build that fails never reaches this script, so its previous
# assets stay, and the website (fetch-builds.sh) serves whatever is there.
#
# Each file is uploaded under a temporary name first, then the old asset
# is deleted and the new one renamed, so a failed upload keeps the old
# file. TARGET.json goes last: it marks the target as complete. A build of
# an older commit (lower revCount) than the published one is skipped, so
# overlapping runs cannot roll a target back. Asset names carry the
# version ("file" in TARGET.json). Superseded files are deleted once the
# new TARGET.json is up.
#
# Needs GH_TOKEN (contents: write) and GITHUB_REPOSITORY.
set -euo pipefail

tag=$1 target=$2 dir=$3
repo=${GITHUB_REPOSITORY:?}
meta="$dir/$target.json"
test -s "$meta" || { echo "publish-build: no $meta" >&2; exit 1; }
cat "$meta"
rev_count=$(jq -r '.revCount // 0' "$meta")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Create the release on first use. Parallel jobs may race on this.
if ! gh release view "$tag" -R "$repo" >/dev/null 2>&1; then
  gh release create "$tag" -R "$repo" --prerelease --target "${GITHUB_SHA:-master}" \
    --title "Latest builds" \
    --notes "Rolling builds from master, one target at a time: each asset is \
replaced only when its own build succeeds, so targets can come from \
different commits. <target>.json names the version of each." \
    || gh release view "$tag" -R "$repo" >/dev/null
fi

assets() { gh api "repos/$repo/releases/tags/$tag" --jq '.assets[] | "\(.id) \(.name)"'; }
# Read through EOF so gh can finish writing even after a match.
asset_id() { assets | awk -v n="$1" '$2 == n && !found { print $1; found = 1 }'; }

# The old metadata names the previously published file.
old_files=
old_meta_id=$(asset_id "$target.json")
if [ -n "$old_meta_id" ]; then
  old_meta=$(curl -fsSL "https://github.com/$repo/releases/download/$tag/$target.json") \
    || old_meta='{}'
  old_count=$(jq -r '.revCount // 0' <<<"$old_meta")
  if [ "$old_count" -gt "$rev_count" ]; then
    echo "Release has $target from revCount $old_count, newer than $rev_count: skipping."
    exit 0
  fi
  old_files=$(jq -r '.file // empty' <<<"$old_meta")
fi

replace() {
  local file=$1 name tmp new_id old
  name=$(basename "$file")
  tmp="$work/next-${GITHUB_RUN_ID:-local}-$name"
  cp -L "$file" "$tmp"
  gh release upload "$tag" -R "$repo" --clobber "$tmp"
  new_id=$(asset_id "$(basename "$tmp")")
  old=$(asset_id "$name")
  if [ -n "$old" ]; then
    gh api -X DELETE "repos/$repo/releases/assets/$old"
  fi
  gh api -X PATCH "repos/$repo/releases/assets/$new_id" -f name="$name" >/dev/null
  rm -f "$tmp"
  echo "Published $name"
}

for f in "$dir"/*; do
  [ "$(basename "$f")" = "$target.json" ] || replace "$f"
done
replace "$meta"

while IFS= read -r old_file; do
  [ -n "$old_file" ] && [ ! -e "$dir/$old_file" ] || continue
  old=$(asset_id "$old_file")
  if [ -n "$old" ]; then
    gh api -X DELETE "repos/$repo/releases/assets/$old"
    echo "Removed $old_file"
  fi
done <<<"$old_files"
