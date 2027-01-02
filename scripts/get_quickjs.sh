#!/bin/sh
# Fetches the QuickJS version NebulaOS was tested with into third_party/quickjs
# (run once before building)
set -e
cd "$(dirname "$0")/.."
COMMIT=f0fd61a8dcbd85ab6cacd6fb48bef919c0bb6930
DIR=third_party/quickjs
if [ -f "$DIR/quickjs.c" ]; then
    echo "$DIR already there (delete it to fetch again)"
    exit 0
fi
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
git clone -q https://github.com/bellard/quickjs "$TMP/src"
git -C "$TMP/src" checkout -q "$COMMIT"
mkdir -p "$TMP/out"
for f in quickjs.c quickjs.h quickjs-atom.h quickjs-opcode.h cutils.c cutils.h \
         dtoa.c dtoa.h libregexp.c libregexp.h libregexp-opcode.h libunicode.c \
         libunicode.h libunicode-table.h list.h LICENSE VERSION; do
    cp "$TMP/src/$f" "$TMP/out/"
done
patch -s -d "$TMP/out" -p1 < scripts/quickjs-nebula.patch
mkdir -p third_party
rm -rf "$DIR"
mv "$TMP/out" "$DIR"
echo "ok: $DIR"
