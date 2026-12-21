# diskOS emulator

Runs the whole diskOS UI on your computer, in a browser page. It is the real `ui/` source, unmodified, built for
your computer's CPU instead of the Disc's.

Needs Docker (or OrbStack) on macOS or Linux, Intel or ARM.

```sh
tools/emulator/run.sh
```

Then open <http://localhost:7070>. The mouse is your finger: click to tap, hold for a long press, drag to swipe. Drag
quickly: the UI ignores a swipe that takes longer than about 0.7 seconds. These always make a quick one:

| Key or button | Trackpad | |
|---|---|---|
| ← or Esc | Two fingers to the right | Back |
| → | Two fingers to the left | Next page: Apps from Home, Options from Now Playing |
| ↑ | | Home; closes Quick Settings |
| ↓ | | Quick Settings |

Two fingers up or down, or a mouse wheel, scroll a list. **Colour** changes the body: teal, black or pink.

The round buttons beside the Disc press its side buttons:

- **Play/pause**.
- **+ and −**: volume; hold to repeat. Settings > Controls can make them switch tracks instead.
- **Power**: click to turn the screen off or on. Hold for two seconds to switch the Disc off, click to start it again.

Stop it with Ctrl-C. Run it again after changing the source: only the changed files are rebuilt.

| Option | |
|---|---|
| `--music FOLDER` | Use your own music, read-only, instead of the sample card |
| `--screen NAME` | First screen: `home`, `library`, `nowplaying`, `settings`, `search`, `quick`, ... |
| `--port N` | Another local port; Music Manager's page gets the next one |
| `--reset` | Start again with a new Disc: forget its settings and library |

Settings and the library are kept between runs in the Docker volume `diskos-emulator-data`, compiled files in
`diskos-emulator-build`. Each `--music` folder has its own settings and library. The page is reachable from
this computer only.

## What is real and what is not

- **Real:** every screen, theme and gesture, animations, the library scanner and its database, cover decoding.
- **No sound.** FiiO's `mq_player` runs only on the Disc. `player.c` takes its place and runs a clock instead of a
  decoder. Play, pause, seek, the play modes, the queue, favourites, playlists and Resume Playback work. Play Through
  Folders and audio settings such as the equalizer are accepted and do nothing.
  `EMU_LOG_PLAYER=1 tools/emulator/run.sh` prints the commands the UI sends.
- **Some details are guesses:** the size of a volume step, how long to hold the power key, which volume key means the
  next track, and that Play starts all songs when nothing was played yet.
- **Music Manager** works: its page is at the emulator's port plus one, <http://localhost:7071>, or press **Music Manager page**
  while the screen is open. The address and QR code on the Disc are the container's own and may not open from
  your computer. With `--music` your folder is read-only, so sending
  and changes to files fail.
- **The Disc is drawn.** To see a real one, save a square picture of its front, cropped to the metal, as
  `tools/emulator/disc.jpg`. Git ignores it: product pictures belong to FiiO.
- **No hardware:** joining Wi-Fi, Bluetooth, Beam, AirPlay, USB and updates do not work. The battery is always
  at 78%.
- **Some characters are missing** (some Chinese ones, for example): the Disc takes them from a font in FiiO's firmware.
- **Speed and feel are not the Disc's.** Your computer is much faster and a mouse is more exact than a finger. Test
  performance and touch on a Disc.

Covers appear after about a minute untouched: the UI prepares them once the screen dims (Settings > Library > Album Art
Cache). Weather starts switched off so that the emulator uses no network by itself.

## How it works

`run.sh` starts a container. In it, `entry.sh` copies the source and builds it with `build.mk`, which reuses
`ui/Makefile` with a native compiler. `card.py` writes the sample card (tagged FLAC headers without audio) and empty
player databases. `shim.c` is preloaded under `mq_ui`: it gives it a shared file as `/dev/fb0`, sockets as the touch
panel and the side buttons, and plain files for `/sys/class`. `server.py` passes the picture, the touches and the button
presses between those and `index.html`.
