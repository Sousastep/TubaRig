#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
#
# One-time setup: creates and trusts a persistent self-signed code-signing
# certificate ("TubaRig Local Dev") in the user's login Keychain so macOS TCC
# remembers TubaRig.app's Microphone permission across rebuilds.

set -euo pipefail

if [[ "$(uname -s)" != "Darwin" ]]; then
    echo "setup-codesign: macOS only"
    exit 1
fi

cert_name="TubaRig Local Dev"
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "$script_dir/.." && pwd)"

valid_ids="$(security find-identity -v -p codesigning 2>/dev/null || true)"
if grep -q "\"$cert_name\"" <<< "$valid_ids"; then
    echo "setup-codesign: '$cert_name' is already installed and valid in Keychain."
    if [[ -d "$repo_root/build/Debug/TubaRig.app" ]]; then
        "$script_dir/codesign-app.sh" "$repo_root/build/Debug/TubaRig.app"
    fi
    exit 0
fi

keychain="$HOME/Library/Keychains/login.keychain-db"
if [[ ! -f "$keychain" ]]; then
    keychain="$HOME/Library/Keychains/login.keychain"
fi

tmpdir="$(mktemp -d -t tubarig-codesign)"
trap 'rm -rf "$tmpdir"' EXIT

all_ids="$(security find-identity -p codesigning 2>/dev/null || true)"
if grep -q "\"$cert_name\"" <<< "$all_ids"; then
    echo "setup-codesign: '$cert_name' is in Keychain; marking it trusted for Code Signing..."
    security find-certificate -c "$cert_name" -p "$keychain" > "$tmpdir/cert.crt"
else
    pass="$(/usr/bin/openssl rand -hex 16)"

    cat > "$tmpdir/openssl.cnf" <<EOF
[req]
distinguished_name = dn
prompt = no

[dn]
CN = $cert_name
O = TubaRig

[v3_codesign]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
extendedKeyUsage = critical,codeSigning
EOF

    echo "setup-codesign: generating '$cert_name' certificate..."
    /usr/bin/openssl req -x509 -newkey rsa:2048 -sha256 -days 3650 -nodes \
        -keyout "$tmpdir/cert.key" \
        -out "$tmpdir/cert.crt" \
        -config "$tmpdir/openssl.cnf" \
        -extensions v3_codesign >/dev/null 2>&1

    /usr/bin/openssl pkcs12 -export \
        -in "$tmpdir/cert.crt" \
        -inkey "$tmpdir/cert.key" \
        -out "$tmpdir/cert.p12" \
        -name "$cert_name" \
        -passout "pass:$pass" >/dev/null 2>&1

    echo "setup-codesign: importing '$cert_name' into $keychain (granting /usr/bin/codesign access)..."
    security import "$tmpdir/cert.p12" \
        -k "$keychain" \
        -P "$pass" \
        -T /usr/bin/codesign >/dev/null
fi

echo "setup-codesign: trusting '$cert_name' for Code Signing (macOS will ask for your password / Touch ID once)..."
security add-trusted-cert -r trustRoot -p codeSign -k "$keychain" "$tmpdir/cert.crt"

valid_ids="$(security find-identity -v -p codesigning 2>/dev/null || true)"
if ! grep -q "\"$cert_name\"" <<< "$valid_ids"; then
    echo "setup-codesign: ERROR: '$cert_name' did not appear as a valid codesigning identity." >&2
    exit 1
fi

echo "setup-codesign: resetting stale ad-hoc Microphone TCC entry for quest.sousastep.TubaRig..."
tccutil reset Microphone quest.sousastep.TubaRig >/dev/null 2>&1 || true

if [[ -d "$repo_root/build/Debug/TubaRig.app" ]]; then
    "$script_dir/codesign-app.sh" "$repo_root/build/Debug/TubaRig.app"
fi

echo "setup-codesign: ready. Launch TubaRig once ('just run') and click Allow on the Mic prompt one final time."
