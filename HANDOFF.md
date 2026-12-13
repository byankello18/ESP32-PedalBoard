# Handoff notes (written 2026-12-13, end of a long session)

Read this first. It says where the project stands, what has been tried, and how the owner wants to work.

## The project
ESP32 pedalboard controller for "Yankello Effects": ESP32 main board, 2 x 12 footswitch boards, 2 RGB buttons under a
480x320 ST7796 screen, 26 APA106/WS2812 LEDs. It sends a 24-character '0'/'1' string at 31250 baud (TX2, GPIO17) to a rack
unit (Arduino Mega, 24 relays). MIDI in on GPIO33 (Morningstar MC6 Pro). The owner cannot change the PCB.
The owner builds in the Arduino IDE: board "ESP32 Dev Module", ESP32 core **3.3.12** (deliberately not 4.x),
partition scheme "Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)". Libraries: Adafruit NeoPixel 1.16.0,
GFX Library for Arduino 1.7.0. GitHub account: byankello18. Repo: byankello18/ESP32-PedalBoard (public).

## Branches, builds, releases
- `main` = stable. Latest stable release is **v1.0.2**. Nothing from 1.1.0 is on main and nothing has been released as stable.
- `dev` = 1.1.0 work. Every push to `dev` makes the workflow (`.github/workflows/build.yml`) compile, stamp the version
  `1.1.0-dev.<run number>`, and replace one rolling pre-release tagged `dev`. Pushing to `dev` therefore replaces the dev release:
  do not push while the owner is installing from it. Put `[skip ci]` in a commit message for notes-only commits.
- Dev builds default to the Dev channel; stable builds to Stable. Same version number on the other channel is offered as SWITCH.
- The newest dev build at the time of writing is **dev.22**. Its firmware is what to test next.
- The owner's board was reverted to 1.0.0 (their own USB build) after dev.19-21 misbehaved. To get dev.22 on it: upload the
  .bin on the 1.0.0 web page (Firmware tab), or flash over USB.

## What 1.1.0 adds (summary; see CHANGELOG.txt and `git log be24853..HEAD`)
- Settings > CHECK FOR UPDATES on the unit (join saved WiFi, ask GitHub, show current -> new, left button cancels, right installs,
  then hold both buttons 3 s to confirm). Code: `ESP_Pedalboard/pedal_github.h`; screens in `display.h`.
- Web page Firmware tab: Stable/Dev switch, check, install, and the old file upload. The install button saves `fwauto` in
  preferences and restarts the unit; at boot `fwAutoBoot()` goes straight to the update screens and installs (no confirm).
- Release JSON is scanned as it streams (`GhScan`); download is SHA-256 verified; `Update.begin()` is done BEFORE the secure
  connection opens; one retry when the secure connection drops; LEDs keep pulsing during waits (`ghWait`/`ghIdle`).
- `ufoBig` (25 KB sprite) is only baked for the UFO boot theme and freed afterwards. Web page is sent in chunks (`upSendApp`).
- Update screens redraw only changed rows (`fwRow`/`fwBarC`, hash cache). WiFi power saving is off during updates.

## What has actually been verified on the real board
Worked: installing from the unit's own screen (several builds in a row), manual .bin upload, flicker "better" after
`WiFi.setSleep(false)`.
NOT verified: the web page since the dev.16 breakage was fixed; the web install button (restart + install); whether the
board freezes while the page loads (see below); dev.22 as a whole.

## Open problem: the board freezes while the web page loads
On dev.20 the LEDs stopped pulsing for minutes while the owner opened the web page (WiFi mode). The main loop was blocked.
Cause unknown. It started around the 1.1.0 dev builds; the page also felt "slow to start" on dev.6/dev.7. dev.22 prints
`WebServer: a request took N ms (METHOD /uri), free memory ..., largest block ...` to Serial when a request blocks over 300 ms,
and `WiFi joined: free memory ..., largest block ...` after joining. Get that output first; do not guess.
Do not assume it is memory. The "page too big" theory is wrong (the page is ~23 KB, only 1.9 KB more than 1.0.2; an earlier
"43 KB" figure was the source file size, not the page).

## Memory facts (measured on the board)
- Before the saucer fix, error screen showed free 76 KB, largest block 33 KB (secure connection: BIGNUM allocation failed).
- Later: free 100 KB, largest block 47 KB (error "generic error", which is a dropped connection, not memory).
- Display work buffer = 60 KB static-ish heap block (`WORK_SZ` 30720 px). Update screens use 480x54 strips (~52 KB of it).
- Idea discussed and approved IN PRINCIPLE by the owner: a lean "service mode" (restart with a flag, smaller 27-row strips
  for the update screens only, running mode must stay pixel-identical). Not started; only build it if the logs show memory
  is really the problem. Proof for "running mode unchanged": simulator screenshots before/after must be byte-identical.

## Mistakes from this session (do not repeat)
- dev.16: a scripted edit of the web page deleted most of the page's JavaScript (everything between two functions). The page
  loaded but stayed empty. `tools/test/pagetest.js` now catches this. Never do range replacements in the page script
  without running the page test.
- dev.18: sent /api/state and /api/nets chunked on a wrong theory; reverted in dev.22.
- Several fixes were pushed as guesses and tested one at a time on the owner's only board. Do not do this.

## How the owner wants to work
- Test before anything goes to `main`; nothing is released as stable until they say so. Keep `dev` for tests.
- Be direct, say what is verified and what is not, no guessing in the owner's hardware time. Ask for the Serial output.
- The owner is frustrated by repeated flash-and-try rounds. Batch changes, prove them offline first, and give a short test list.
- Deferred (do not build unless asked): auto-send to the rack after a quiet period, rack heartbeat/periodic resend,
  presets, PIN on the update page, screen dim.
- Power: the board shows blue LEDs at full brightness and a white screen at power-on and sometimes boot-loops from cold; that is
  pre-firmware hardware (floating LED data lines, always-on backlight). A 1700 mA supply is in use; a larger one was discussed.

## Offline tests (no hardware)
`bash tools/test/run.sh` (needs g++, libssl-dev, node). It compiles the sketch against stand-ins in `tools/test/stub`, runs the
simulated unit (screens, menus, WiFi mode, web routes, mocked GitHub check/install/failures) with sanitizers, then runs the
web page's real script in a fake browser against the unit's real state data. It cannot test the radio, the real secure
connection or real memory.

## Plan with a spare ESP32 (the owner may plug one in)
A spare ESP32 of the same module without the screen/buttons can still test: WiFi join, web page load time and stalls,
memory numbers, the GitHub check and install, repeated many times. Before relying on it, read the code for what happens at
startup with no footswitch boards/screen attached. Add a Serial command to press the two buttons so the confirm flow can be
driven from the computer. Flicker and power behaviour cannot be tested there.

## Gotchas in the code
- Arduino auto-prototypes functions in the .ino: structs/enums must be above functions; headers are not auto-prototyped, so
  forward-declare (see the `gh*` declarations at the top of `pedal_update.h`, and `uiGo` before the includes).
- The display runs in a FreeRTOS task on core 0 and reads shared state (`ui`, `upUi`, `fwUi`). Bump `ui.version` to redraw.
  The display must not read Preferences (use the cached `fwChanSel`).
- Preferences namespace "pedal": cfg, names, chcol, wssid/wpass, fwchan (0 stable, 1 dev, 255/absent = by build), fwauto (temporary).
- A real compile is only done by GitHub Actions (core 3.3.12). Check the run before sending anyone a build; a core download
  504 once failed a run and a rerun fixed it (`gh run rerun <id> --failed`).
