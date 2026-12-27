#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail

if [[ $# != 2 || -z $1 || -z $2 ]]; then
    echo "usage: $0 <biome_id> <output_dir>" >&2
    exit 2
fi
biome=$1
root=$(cd "$(dirname "$0")/.." && pwd)
app="${TUBARIG_APP:-$root/build/Debug/TubaRig.app/Contents/MacOS/TubaRig}"
fixtures="$root/tests/fixtures/biomes"
if [[ ! -x $app ]]; then
    echo "Build TubaRig first with just build" >&2
    exit 1
fi
mkdir -p "$2"
out=$(cd "$2" && pwd)
home=$(mktemp -d "${TMPDIR:-/tmp}/tubarig-biomes.XXXXXXXX")
trap 'rm -rf "$home"' EXIT
export CFFIXED_USER_HOME="$home"

rig=(--rig "$fixtures/dense_rig.tubarig.json")
bindings=("${rig[@]}" --bindings "$fixtures/dense_bindings.tubabind.json")
capture() {
    local name=$1 theme=$2
    shift 2
    "$app" --no-audio --biome "$biome" --theme "$theme" "$@" --snapshot "$out/$name.png"
}

for theme in light dark hc; do
    capture "rig_$theme" "$theme" "${rig[@]}" --view rig
    capture "bindings_$theme" "$theme" "${bindings[@]}" --view bindings
    capture "visuals_$theme" "$theme" "${rig[@]}" --visuals "$fixtures/dense_visuals.tubavfx.json" --view visuals --zoom 0.48
    capture "split_$theme" "$theme" "${bindings[@]}" --view rig --split --zoom 0.4
    capture "edge_cases_$theme" "$theme" --rig "$fixtures/edge_cases.tubarig.json" --view rig --zoom 1.25
done
for view in rig bindings; do
    patch=("${rig[@]}")
    if [[ $view == bindings ]]; then patch=("${bindings[@]}"); fi
    capture "${view}_dark_overview" dark "${patch[@]}" --view "$view" --zoom 0.55
    capture "${view}_dark_closeup" dark "${patch[@]}" --view "$view" --zoom 1.8
done
