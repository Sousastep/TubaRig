#!/usr/bin/env bash
# Installs the headless player's boot service on the Pi (PLAN_PI 13c):
#   sudo ~/TubaRig/scripts/install-player.sh
# Writes /etc/systemd/system/tubarig-player.service, and ~/.config/TubaRig/player.conf if there is
# none yet, then starts the service. Undo: sudo systemctl disable --now tubarig-player
set -euo pipefail
[[ $EUID -eq 0 && -n "${SUDO_USER:-}" ]] || { echo "Run it with sudo from your own account."; exit 1; }
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
home=$(getent passwd "$SUDO_USER" | cut -d: -f6)
[[ -x "$repo/build-linux/tubarig-player" ]] || { echo "Build it first: just build-linux"; exit 1; }

conf="$home/.config/TubaRig/player.conf"
if [[ ! -f "$conf" ]]; then
    install -d -o "$SUDO_USER" -g "$SUDO_USER" "$home/.config/TubaRig"
    cat > "$conf" <<CONF
# The player's rig and audio interface. After a change: sudo systemctl restart tubarig-player
# A folder of exports ("Export for player" in TubaRig, then just send-rig): the newest is played.
# Or one export, or one .tubaperf.json
PERFORMANCE=$home/rigs
# Part of the interface's name (tubarig-player --list)
DEVICE=AMS-24
RATE=48000
# Samples per block, and how many blocks of output are buffered: smaller is quicker, bigger is safer
BLOCK=128
PERIODS=2
CONF
    chown "$SUDO_USER:$SUDO_USER" "$conf"
    install -d -o "$SUDO_USER" -g "$SUDO_USER" "$home/rigs"
fi

sed -e "s|@USER@|$SUDO_USER|g; s|@REPO@|$repo|g; s|@HOME@|$home|g" "$repo/player/tubarig-player.service" > /etc/systemd/system/tubarig-player.service
systemctl daemon-reload
systemctl enable tubarig-player
systemctl restart tubarig-player
sleep 3
systemctl --no-pager --lines=15 status tubarig-player
