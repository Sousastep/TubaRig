#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Retakes the manual's scripted screenshots (manual/img/*.webp) with the Debug app and the factory
# presets, in a scratch home: no audio, and your own rig isn't touched. Needs cwebp (brew install webp).
# The pictures of single windows (presets, takes, script) and perform.webp (it has live meters) are taken by hand.
#   just docs-screenshots
set -euo pipefail
cd "$(dirname "$0")/../.."
app="$PWD/build/Debug/TubaRig.app/Contents/MacOS/TubaRig"
img="$PWD/manual/img"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/tubarig-shots.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
export CFFIXED_USER_HOME="$tmp/home"
mkdir -p "$CFFIXED_USER_HOME/Library/Application Support" "$img"

# A Performance holds its rig and bindings: --rig and --bindings want them as files
python3 - "$tmp" <<'PY'
import json, sys
from pathlib import Path
for f in Path("presets/factory").glob("*.tubaperf.json"):
    performance = json.loads(f.read_text())["performance"]
    name = f.name.removesuffix(".tubaperf.json")
    for key, ext in (("rig", "tubarig"), ("bindings", "tubabind")):
        Path(sys.argv[1], f"{name}.{ext}.json").write_text(json.dumps(performance[key]))
PY

crop=()  # cwebp's -crop x y w h, for the next shots
shot() {  # name, factory Performance, flags...
    local name=$1 preset=$2
    shift 2
    "$app" --no-audio --rig "$tmp/$preset.tubarig.json" --bindings "$tmp/$preset.tubabind.json" "$@" --snapshot "$tmp/$name.png" > /dev/null
    cwebp -quiet -q 88 ${crop[@]+"${crop[@]}"} "$tmp/$name.png" -o "$img/$name.webp"
    echo "manual/img/$name.webp"
}
pd=(--theme light --biome pd)

shot rig "Dub Delay Solo" "${pd[@]}" --view rig --panels --select delay --size 1440x800
shot split "Wobble Bass" "${pd[@]}" --view rig --split --panels --select filter --zoom 0.55 --size 1440x800
shot visuals "Clean Tuba" "${pd[@]}" --visuals "presets/factory/SousaVFX.tubavfx.json" --view visuals --zoom 0.5 --size 1440x800
shot gallery "Clean Tuba" --theme dark --biome pd --biome-gallery --size 1100x1760
crop=(-crop 28 82 1460 1420)  # the canvas alone
shot routing "Gain Stage" "${pd[@]}" --view rig --zoom 0.9 --size 1100x860
shot wobble "Synced Wobble" "${pd[@]}" --view rig --size 1100x860
shot clearwater "Gain Stage" --theme dark --biome clearwater --view rig --zoom 0.9 --size 1100x860
crop=(-crop 28 440 1740 880)
shot bindings "Clean Tuba" "${pd[@]}" --view bindings --zoom 0.95 --size 1240x860
