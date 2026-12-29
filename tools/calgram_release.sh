#!/usr/bin/env bash
# Opens a sealed build from GitHub and makes the zip agents get, signed.
# Runs on Erwin's Mac, where the two private keys are (~/.calgram-keys).
#
#   tools/calgram_release.sh <Calgram-50-abc1234.sealed> [folder]
#
# Makes Calgram-50-abc1234.zip and .zip.sig. Both go to the CRM server's
# data/calgram/, the .sig first. Needs OpenSSL 3 (not macOS's own).
set -euo pipefail
KEYS=${CALGRAM_KEYS:-$HOME/.calgram-keys}
SEALED=$1
OUT=$(mkdir -p "${2:-.}" && cd "${2:-.}" && pwd)
NAME=$(basename "$SEALED" .sealed)
[[ $NAME =~ ^Calgram-[0-9]+-[0-9a-f]{7,}$ ]] || { echo "Not a build's name: $NAME" >&2; exit 1; }
[ ! -e "$OUT/$NAME.zip" ] || { echo "Already there: $OUT/$NAME.zip" >&2; exit 1; }
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT

openssl cms -decrypt -binary -inform DER -in "$SEALED" \
    -recip "$KEYS/build_seal.crt" -inkey "$KEYS/build_open.key" -out "$TMP/build.tgz"
mkdir "$TMP/files"
tar -xzf "$TMP/build.tgz" -C "$TMP/files" Calgram.exe Calgram.exe.sha256.txt
WANT=$(cut -c1-64 "$TMP/files/Calgram.exe.sha256.txt")
HAVE=$(openssl dgst -sha256 -r "$TMP/files/Calgram.exe" | cut -c1-64)
[ "$WANT" = "$HAVE" ] || { echo "Calgram.exe doesn't match its fingerprint." >&2; exit 1; }

(cd "$TMP/files" && zip -q "$TMP/$NAME.zip" Calgram.exe Calgram.exe.sha256.txt)
SHA=$(openssl dgst -sha256 -r "$TMP/$NAME.zip" | cut -c1-64)
# The same text as in Telegram/SourceFiles/calgram/calgram_signature.cpp.
printf 'Calgram update\n%s.zip\n%s\n' "$NAME" "$SHA" > "$TMP/message"
openssl pkeyutl -sign -rawin -inkey "$KEYS/update_sign.key" -in "$TMP/message" -out "$TMP/sig"
openssl base64 -A -in "$TMP/sig" -out "$OUT/$NAME.zip.sig"
mv "$TMP/$NAME.zip" "$OUT/$NAME.zip"
echo "Calgram.exe $HAVE"
echo "Made $OUT/$NAME.zip and .sig"
