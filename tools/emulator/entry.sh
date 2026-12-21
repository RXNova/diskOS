#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Runs inside the container: build the UI from /repo, lay out a Disc around it, and keep it running.
set -euo pipefail
emu=/repo/tools/emulator
mkdir -p /build/src /build/deps /build/out

echo "Building the UI (the first build takes a few minutes)..."
rsync -a --delete --exclude '*.o' --exclude '*.d' --exclude '*.raw' --exclude 'mq_ui*' --exclude '/ui/third_party/out' \
    --include '/ui/***' --include '/tools/***' --exclude '*' /repo/ /build/src/
if ! make -j"$(nproc)" -C /build/src/ui -f /build/src/tools/emulator/build.mk CROSS=/opt/host/ HB_CROSS=/opt/host/ \
        DEP_OUT=/build/deps OUT=/build/out LDFLAGS='-pthread -Wl,--gc-sections' emulator > /build/build.log 2>&1; then
    grep -E 'error|\*\*\*' /build/build.log | head -20
    echo "The build failed. Its last lines:"; tail -20 /build/build.log
    exit 1
fi
[ "${1:-}" != build ] || { echo "Built."; exit 0; }

# --- the Disc's hardware, as files shim.c points the UI at
sys=/run/emu/sys/class
mkdir -p $sys/{backlight/backlight,power_supply/cw221X-bat,block/mmcblk0,input,net,rfkill,bluetooth}
truncate -s $((360 * 360 * 4)) /run/emu/fb
echo '/dev/mmcblk0p1 /tmp/sdcard exfat rw 0 0' > /run/emu/mounts
mkdir -p $sys/input/event0/device
echo x2000_key > $sys/input/event0/device/name     # the side buttons
rm -f /run/emu/off /run/emu/keys; mkfifo /run/emu/keys
cd $sys/power_supply/cw221X-bat
echo 78 > capacity; echo Discharging > status; echo Good > health; echo 42 > cycle_count; echo 285 > temp; echo -90000 > current_now
cd /
mkdir -p /etc/product_version
printf 'PRODUCT=SNOWSKY_DISC\nMAIN_OS_VER=257\n' > /etc/product_version/version.in

# --- its storage: settings and library stay in the /usr/data volume, the card is made fresh each time
mkdir -p /usr/data/fiio/db
python3 -B $emu/card.py databases /usr/data/fiio/db
[ -n "${EMU_OWN_MUSIC:-}" ] || python3 -B $emu/card.py card /tmp/sdcard
# first run: no network use unless it is turned on, and covers prepared without playing each song first
[ -e /usr/data/diskos.conf ] || printf 'weather_on=0\nartcache=1\n' > /usr/data/diskos.conf
rm -f /usr/data/diskos_boot.log

python3 -B $emu/server.py &
until [ -S /run/emu/touch.sock ] && [ -S /run/emu/buttons.sock ]; do sleep 0.1; done

# --- start as the firmware does: the UI, then the player through the UI's launcher; restart the UI if it stops
cp /build/out/mq_player /usr/bin/mq_player
ln -sf /build/out/mq_ui /usr/data/mq_player
export LD_PRELOAD=/build/out/shim.so
boot() {
    rm -rf /tmp/.diskos*
    printf 'diskos\n' > /tmp/.diskos_boot_select
    echo 9 > $sys/backlight/backlight/brightness
    echo 0 > $sys/backlight/backlight/bl_power
    (sleep 2; exec /usr/data/mq_player) &
}
echo "Ready: http://localhost:${EMU_PORT:-7070}"
tail -n +1 -F /usr/data/diskos_boot.log 2>/dev/null &
trap 'exit 0' INT TERM          # the container ends with this script, whatever else is running
boot
while true; do
    (exec -a mq_ui /build/out/mq_ui "${EMU_SCREEN:-home}") &
    status=0; wait $! || status=$?
    if [ -e /run/emu/off ]; then
        echo "The Disc is off: its power button starts it again"
        while [ -e /run/emu/off ]; do sleep 0.2; done
        boot
    else
        echo "mq_ui stopped with status $status, starting it again"
        sleep 1
    fi
done
