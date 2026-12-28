#!/usr/bin/env bash
# Biome canvas benchmark (PLAN_BIOMES §6): canvas-fps for each biome on the 20-box Rig gate and
# the three dense fixtures, at zoom 1 and with a continuous zoom sweep. Debug app, --no-audio,
# dark theme (process-only), --zoom 1, through the bundle as `just canvas-fps` runs it. Each run
# gets a fresh scratch CFFIXED_USER_HOME (open --env), so nothing it saves at quit (ui-zoom.txt,
# view-state.txt, biome.json, ...) can touch the user's real state. The 20-box Rig is generated.
# Usage: scripts/biome-bench.sh [OUT.tsv] [seconds] [biomes...]  (an OUT.tsv first also writes the table there)
#   (default: 5 pd drafting underpass cut-paper night-garden loom mecha-hud cyberdeck callout
#    black-tide jellybean ion-kiln mossgrove sporeglow clearwater)
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ "${1:-}" == *.tsv ]]; then
    mkdir -p "$(dirname "$1")"
    exec > >(tee "$1")
    shift
fi
secs="${1:-5}"; shift || true
biomes=("$@")
[[ $# -eq 0 ]] && biomes=(pd drafting underpass cut-paper night-garden loom mecha-hud cyberdeck callout black-tide jellybean ion-kiln mossgrove sporeglow clearwater)
fx="$PWD/tests/fixtures/biomes"
app=build/Debug/TubaRig.app
printf "biome\tfixture\tmode\tfps\tmean_ms\tmax_ms\tgap_ms\tdetail\n"
run() {
    local biome="$1" name="$2" mode="$3"; shift 3
    local out; out="$(mktemp -t tubarig-bench)"
    local home; home="$(mktemp -d "${TMPDIR:-/tmp}/tubarig-bench-home.XXXXXXXX")"
    local extra=()
    [[ "$mode" == sweep ]] && extra=(--zoom-sweep)
    open -W -n --env "CFFIXED_USER_HOME=$home" --stdout "$out" "$app" --args --no-audio --theme dark --biome "$biome" --zoom 1 --canvas-fps "$secs" ${extra[@]+"${extra[@]}"} "$@"
    local line detail
    line="$(grep 'frames/s' "$out" || true)"
    detail="$(grep 'canvas-fps: zoom=' "$out" | sed 's/canvas-fps: //' || true)"
    local fps mean max gap
    fps="$(sed -E 's/.* ([0-9.]+) frames\/s.*/\1/' <<<"$line")"
    mean="$(sed -E 's/.*paint ([0-9.]+) ms mean.*/\1/' <<<"$line")"
    max="$(sed -E 's/.*mean, ([0-9.]+) ms max.*/\1/' <<<"$line")"
    gap="$(sed -E 's/.*longest gap ([0-9.]+) ms.*/\1/' <<<"$line")"
    printf "%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n" "$biome" "$name" "$mode" "$fps" "$mean" "$max" "$gap" "$detail"
    rm -f "$out"
    rm -rf "$home"
}
for biome in "${biomes[@]}"; do
    for mode in zoom1 sweep; do
        run "$biome" rig20 "$mode"
        run "$biome" dense_rig "$mode" --rig "$fx/dense_rig.tubarig.json" --view rig
        run "$biome" dense_bindings "$mode" --rig "$fx/dense_rig.tubarig.json" --bindings "$fx/dense_bindings.tubabind.json" --view bindings
        run "$biome" dense_visuals "$mode" --rig "$fx/dense_rig.tubarig.json" --visuals "$fx/dense_visuals.tubavfx.json" --view visuals
    done
done
