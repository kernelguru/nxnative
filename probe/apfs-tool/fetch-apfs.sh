#!/bin/sh
# aurora-silicon/apfs at a pinned commit, with patches/ applied, into apfs-tool/apfs
set -e
cd "$(dirname "$0")"
rm -rf apfs
git init -q apfs
git -C apfs fetch -q --depth 1 https://github.com/aurora-silicon/apfs 4974f85d6d45354e1596cad9c46cc697ab90d1cf
git -C apfs checkout -q FETCH_HEAD
for p in patches/*.patch; do git -C apfs apply "../$p"; echo "applied $p"; done
