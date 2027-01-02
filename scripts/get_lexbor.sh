#!/bin/sh
# Fetches the Lexbor version NebulaOS is built with into third_party/lexbor
set -e
cd "$(dirname "$0")/.."
DIR=third_party/lexbor
[ -f "$DIR/source/lexbor/html/parser.c" ] && { echo "$DIR already there"; exit 0; }
git clone -q https://github.com/lexbor/lexbor "$DIR"
git -C "$DIR" checkout -q a8452799d7ef0563e465d04ae3cad0bc17b1e5a1
echo "ok: $DIR"
