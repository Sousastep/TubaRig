#!/usr/bin/env bash
# Copies an "Export for player" folder to the Pi and restarts its player with it (PLAN_PI 13d). From the Mac:
#   scripts/send-rig.sh USER@HOST [EXPORT-FOLDER]     (default: the newest export)
set -euo pipefail
host=$1
exports="$HOME/Library/Application Support/TubaRig/exports"
folder="${2:-}"
if [[ -z "$folder" ]]; then
    # Names start with the time
    folder=$(find "$exports" -mindepth 1 -maxdepth 1 -type d -name '20*' 2>/dev/null | sort | tail -1)
    [[ -n "$folder" ]] || { echo "Nothing exported yet: in TubaRig, Save, Export for player."; exit 1; }
fi
folder="${folder%/}"
[[ -f "$folder/export.json" ]] || { echo "Not an export for the player: $folder"; exit 1; }
name=$(basename "$folder")
echo "Sending $name"
# Under a hidden name until it is all there: the player skips those
incoming=".incoming-$$"
tar -C "$(dirname "$folder")" --no-mac-metadata --no-xattrs -cf - "$name" | ssh "$host" "mkdir -p rigs/$incoming && tar -C rigs/$incoming -xf -"
printf '%s' "$name" | ssh "$host" '
    set -e
    name=$(cat); cd ~/rigs
    if [ -e "$name" ]; then echo "Already there"; rm -r "'"$incoming"'"; else mv "'"$incoming"'/$name" . && rmdir "'"$incoming"'"; fi
    sync
    pid=$(systemctl show -p MainPID --value tubarig-player 2>/dev/null || echo 0)
    if [ "$pid" != 0 ]; then kill "$pid"; sleep 5; journalctl -u tubarig-player --no-pager -o cat --since -5s | grep -E "rig:|playing:|MISSING|nowhere|newer|waiting" || true
    else echo "The player service is not running: it plays this at its next start"; fi'
