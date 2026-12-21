#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Run the whole diskOS UI on this computer, in a browser page. See README.md.
set -eu
usage() { echo "usage: $0 [--music FOLDER] [--port N] [--screen NAME] [--reset]
  --music FOLDER  use your own music (read-only) instead of the sample card
  --port N        local port for the page (default 7070); Music Manager's page gets the next one
  --screen NAME   first screen: home, library, nowplaying, settings, search, quick, ...
  --reset         forget the emulated Disc's settings and library first" >&2; exit 2; }
repo=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
port=7070 screen=home music= reset=
while [ $# -gt 0 ]; do
    case $1 in
        --music) [ -d "${2:-}" ] || usage; music=$(CDPATH= cd -- "$2" && pwd); shift ;;
        --port) port=${2:?}; shift ;;
        --screen) screen=${2:?}; shift ;;
        --reset) reset=1 ;;
        *) usage ;;
    esac
    shift
done
docker build -q -t diskos-emulator "$repo/tools/emulator" >/dev/null
# each music folder has its own Disc, or its library would show another one's songs
data=diskos-emulator-data
[ -z "$music" ] || data=$data-$(printf %s "$music" | cksum | cut -d" " -f1)
[ -z "$reset" ] || docker volume rm -f "$data" >/dev/null
# the card itself is writable memory (the UI keeps its cover cache there); your own files stay read-only
set -- --tmpfs /tmp/sdcard
[ -z "$music" ] || set -- "$@" -v "$music:/tmp/sdcard/Music:ro" -e EMU_OWN_MUSIC=1
# the Disc's clock shows local time (POSIX zones count the other way: +0100 is "LOCAL-01:00")
zone=$(date +%z | sed -E 's/^\+(..)(..)$/LOCAL-\1:\2/; s/^-(..)(..)$/LOCAL+\1:\2/')
tty=; [ ! -t 0 ] || tty=-t
exec docker run --rm -i $tty --init --name diskos-emulator -p "127.0.0.1:$port:7070" -p "127.0.0.1:$((port + 1)):80" \
    -e TZ="$zone" -e EMU_PORT="$port" -e EMU_SCREEN="$screen" ${EMU_LOG_PLAYER:+-e EMU_LOG_PLAYER=1} \
    -v "$repo:/repo:ro" -v diskos-emulator-build:/build -v "$data:/usr/data" "$@" diskos-emulator
