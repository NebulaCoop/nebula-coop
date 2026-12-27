#!/bin/sh
# SPDX-FileCopyrightText: 2026 keepvaibin
# SPDX-License-Identifier: GPL-3.0-only
# release_upload.sh TAG FILE...: the release workflow's one way to add files to a release (gh release upload --clobber).
# A draft takes them. A published release takes only files it does not have (the Mac app that came later, and its manifest):
# one it has already is refused, and so is a release that is not there, so a workflow run again after the release went out
# cannot put new packages under the signatures made for the old ones (D-09). A draft loses the signatures over each file put
# there again (below); installer/sign-release.ps1 checks every signature of a draft against its file again before the
# draft is published, and signs what was added to a published one.
#
# Needs GH_TOKEN and GITHUB_REPOSITORY, as a workflow step has them.
set -eu
[ $# -ge 2 ] || { echo "usage: release_upload.sh TAG FILE..." >&2; exit 2; }
tag=$1
shift
draft=$(gh release view "$tag" --repo "$GITHUB_REPOSITORY" --json isDraft --jq .isDraft) ||
  { echo "release_upload.sh: there is no release $tag" >&2; exit 1; }
assets=$(gh release view "$tag" --repo "$GITHUB_REPOSITORY" --json assets --jq '.assets[].name')
if [ "$draft" != true ]; then
  for file in "$@"; do
    name=${file##*/}
    if printf '%s\n' "$assets" | grep -qxF "$name"; then
      echo "release_upload.sh: $tag is published and has $name: it is not replaced (tag a new version, or make it a draft again first)" >&2
      exit 1
    fi
  done
  # Nothing there is replaced, so no signature goes stale: SHA256SUMS is written again by installer/sign-release.ps1.
  gh release upload "$tag" "$@" --repo "$GITHUB_REPOSITORY"
  exit 0
fi
# A file put there again (a run again before publishing, after installer/sign-release.ps1 signed the draft) makes what was
# signed over it stale: its <file>.sig, SHA256SUMS, and for a new unsigned Android app the signed one made from the old.
# They are taken away first, so the draft never holds a signature for another file and the signing script signs again.
for file in "$@"; do
  name=${file##*/}
  stale="$name.sig SHA256SUMS"
  case $name in *-Android-unsigned.apk) signed=${name%-unsigned.apk}.apk; stale="$stale $signed $signed.sig" ;; esac
  for asset in $stale; do
    if printf '%s\n' "$assets" | grep -qxF "$asset"; then
      gh release delete-asset "$tag" "$asset" --repo "$GITHUB_REPOSITORY" --yes
      assets=$(printf '%s\n' "$assets" | grep -vxF "$asset" || true)
      echo "release_upload.sh: $asset was made for the $name before this one: taken away"
    fi
  done
done
gh release upload "$tag" "$@" --repo "$GITHUB_REPOSITORY" --clobber
