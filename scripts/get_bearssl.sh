#!/bin/sh
# Fetches BearSSL and turns the host's root certificates into apps/web/trust.inc
set -e
cd "$(dirname "$0")/.."
[ -f third_party/bearssl/Makefile ] || git clone https://www.bearssl.org/git/BearSSL third_party/bearssl
make -C third_party/bearssl
third_party/bearssl/build/brssl ta /etc/ssl/certs/ca-certificates.crt > apps/web/trust.inc
echo "ok: apps/web/trust.inc"
