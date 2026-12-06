#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Signs TubaRig.app with a persistent local Keychain identity ("TubaRig Local Dev"
# or "Apple Development: ...") so macOS TCC binds Microphone permission to the
# certificate rather than a changing per-build cdhash.
#
# Falls back cleanly to ad-hoc signing when no Keychain identity is visible
# (fresh clone, CI, or a sandboxed build without Keychain access).

set -euo pipefail

if [[ "$(uname -s)" != "Darwin" ]]; then
    exit 0
fi

bundle="${1:?Usage: codesign-app.sh <path/to/TubaRig.app>}"
if [[ ! -d "$bundle" ]]; then
    exit 0
fi

xattr -d com.apple.quarantine "$bundle" 2>/dev/null || true

identity="${TUBARIG_CODESIGN_IDENTITY:-}"
if [[ -z "$identity" ]]; then
    identities="$(security find-identity -v -p codesigning 2>/dev/null || true)"
    identity="$(printf '%s\n' "$identities" | awk '/"TubaRig Local Dev"/ && !n++ { print $2 }')"
    if [[ -z "$identity" ]]; then
        identity="$(printf '%s\n' "$identities" | awk '/"Apple Development:/ && !n++ { print $2 }')"
    fi
fi

if [[ -z "$identity" ]]; then
    if ! codesign --verify --strict "$bundle" >/dev/null 2>&1; then
        codesign --force --sign - "$bundle"
    fi
    echo "codesign-app: ad-hoc signed (no Keychain identity visible; run 'just setup-codesign' once so macOS remembers Mic permission)"
    exit 0
fi

current_info="$(codesign -dvvv "$bundle" 2>&1 || true)"
if [[ -z "${TUBARIG_CODESIGN_IDENTITY:-}" ]] \
    && codesign --verify --strict "$bundle" >/dev/null 2>&1 \
    && ! printf '%s\n' "$current_info" | grep -q '^Signature=adhoc$'; then
    exit 0
fi

codesign --force --preserve-metadata=entitlements --timestamp=none --generate-entitlement-der --sign "$identity" "$bundle"
signed_info="$(codesign -dvvv "$bundle" 2>&1)"
authority="$(printf '%s\n' "$signed_info" | awk -F= '/^Authority=/ && !n++ { print $2 }')"
echo "codesign-app: signed $(basename "$bundle") with '${authority:-$identity}'"
