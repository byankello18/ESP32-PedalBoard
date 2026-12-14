# Handoff notes (updated 2026-12-14; read "Where things stand" first)

## Checklist session, 2026-12-14 (owner's computer, real board on COM5; newest first)
- **1.1.0 RELEASED to main on the owner's go** (main fast-forwarded to dev a6eeb28 = the code of dev.34; main had
  nothing dev lacked). Board runs dev.34, installed with CHECK driven over Serial; the owner played on dev.33/dev.34
  (log clean: every footswitch press and MC6 preset sent once, memory steady at 156 KB free / 47 KB block). Item 3 was
  shorter sessions, accepted by the owner. Next on the board: Stable channel + CHECK should offer 1.1.0 as a SWITCH.
- **What went into 1.1.0 after the checklist started** (all on the real board): the MIDI auto-send; the new CHAIN page
  with named groups and a tuner channel; group names in the unit's Exclusion groups menu; the tuner pulse starting
  smoothly. See CHANGELOG.txt and the design notes below.
- **MIDI auto-send (owner's request, in 1.1.0, always on, no setting).** A burst of PCs is sent to the rack once when
  MIDI_SETTLE_MS (150 ms, owner's choice; same constant as the screen) passes with no change (`midiSettle`). PC 100 still
  sends at once; a footswitch press still sends everything. Staging was never deliberate: PC 100 was only there to send
  one rack change per preset. Owner's MC6 timing, measured from Serial: a preset is PC 0, 2-6 channel PCs, PC 100, within
  0-71 ms; gaps inside a preset up to ~70 ms; presets at least 510 ms apart. Test build C on the real board: 8 presets
  with PC 100 sent once each; 4 without PC 100 sent once each after the quiet time; 2 without PC 100 not sent because
  the rack already had that state; no preset split. The "STAGED - SEND PC 100" text can no longer show in practice.
- Ideas from the owner for 1.2 (not started):
  - Preset name from the MC6, optional: the MC6 sends the name as SysEx text; if present, the board shows it in place of
    the "MIDI" toast, otherwise nothing changes. Needs a SysEx parser (the board drops SysEx today); check the MC6 Pro's
    custom SysEx support and length limit in Morningstar's manual first. Owner wants the names on the MC6, not the board.
  - BUILT in 1.1.0 (owner's call), as it is now in display.h (drawChainPage / chainSlots) and renderLedsNow. Every
    owner decision below came from mockups or from looking at test builds on the real board:
    - CHAIN page: every named pedal is a tile on one cable, IN at the BOTTOM RIGHT, AMP at the TOP LEFT, every row read
      right to left. On = outlined in the ON colour, the cable goes into it; off = dimmed, the cable runs over it. The
      cable runs along the TOP of each row so it never crosses a name. No channel numbers (owner): names take two lines
      when needed (F_SM, else F_XS, else shortened). Unnamed channels only show while on ("CH 7"). Layout: 1 row up to 4
      tiles, 2 up to 10, 3 up to 15, else 4; each row spread over the full width.
    - Exclusion group = ONE tile. A member on: that pedal, at its OWN place in the chain (owner: order must be faithful).
      All off: the group's name ("GROUP n" if unnamed), dimmed, at the MEDIAN member's place ("where most of them are",
      owner). A bar in the group's colour (GRP_RGB) at the bottom of the tile. Group names: web page, key "gnames",
      in backup/restore, also shown in the unit's Exclusion groups list and editor title.
    - Tuner channel: web page Settings, key "tuner" (0 = none). Left out of the chain. While on: the CHAIN page only
      shows the chain greyed out with a band in the ON colour, "TUNER . MUTED" in dark text (owner picked "tuner 2" of
      four); on EVERY page the LEDs of the pedals that are on pulse (1.6 s, down to 12 %), starting at full brightness
      when the tuner goes on (dev.33 started mid-wave and could jump: owner saw it, fixed in dev.34). The tuner's own
      LED stays steady. The board cannot hear the guitar: status only.
  - Back burner: show the DD500's delay time. The board has its own MIDI cable from the MC6, so it cannot read the
    DD500; it could only show what the MC6 sends (clock/tempo or CCs on the DD500's channel), not the pedal's real value.
- Owner's view on releases: the notes are written for someone coming from the last stable build (1.0.2); fixes to
  features that were new in the same release are folded in, test aids (Serial "k") are left out.
- **LEDs stopped 2-3 s on EVERY web page GitHub check (fixed after dev.30, measured on the real board).**
  The LED task was held (`GhLedHold` in `ghFetch`) and the secure connection's handshake inside `http.GET()` blocks the
  loop 2.3-2.9 s with no `ghIdle` call. The Serial report hid it half the time: a pause is noted at the next redraw, and
  the line printed before that redraw, so lines alternated "2.7 s / 14 ms" (dev.27's "19 ms" was the same artefact).
  Fix: the report counts a pause still going on (`updateTick`), and `ghFetch` no longer holds the LED task (the hold was
  for RMT channel re-creation, gone since dev.26's `stripShow`). `ghInstall` keeps its hold (UI_FW, task not running).
  Test builds flashed over USB, web checks driven from the PC (`GET http://pedalboard.local/api/fwcheck`):
  report fix only: 4/4 checks paused 2.4-2.5 s; with the fix: 10/10 checks OK, longest LED pause 19 ms each,
  largest block 43-47 KB, LED task stack 2 KB unused. Free memory at check start drifts ~0.3 KB per check
  (91 -> 88 KB over 10; dev.30 showed the same); WiFi mode ends with a restart, so it does not accumulate.
- First WiFi join after a USB flash failed twice with reason 2 then 202 (auth) until the 20 s fallback to the
  hotspot; after a restart it joined at once. Not seen after OTA installs. Router or post-flash; firmware unchanged.
- Local build on this computer: arduino-cli 1.6.0 + core 3.3.12 + the pinned libraries in the agent's scratch folder,
  compiled through a `subst` drive (the toolchain's include paths exceed 260 chars otherwise); flashing with
  esptool 5.3.1: boot_app0 at 0xe000, app at 0x10000 (settings kept). First core compile ~20 min (antivirus).
- Driving the menus from Serial in CUSTOM mode: `k 12`, 4 x `k 1` (SETTINGS), `k 2`, 8 x `k 1` (WIFI MODE), `k 2`.
  The path further down assumes 1 to 1 mode, where the menu skips the two greyed rows.
- Builds today: dev.29 via CHECK, dev.30 and dev.31 via the web install, dev.32-34 via CHECK; test builds C-H flashed
  over USB in between (with the owner's OK). dev.28 = dev.27 + library pin
  (NeoPixel 1.16.0, GFX 1.7.0 in `build.yml`; same versions dev.27 was built with). dev.29 = quick boot fix below.
- Checklist so far, on the real board with Serial logged:
  - 5 CHECK with nothing new: passed ("up to date", left button cancel clean).
  - 2 Web page: passed. First page send 3.7 s with LEDs' longest pause 19 ms; reload quick (no slow request logged);
    web GitHub check 2.5-2.7 s, mDNS paused, 89-90 KB free / 47 KB block; saves on every tab, backup, restore all OK.
  - 4 Power off/on: passed (owner, during normal use).
  - 1 Web Install button: **FAILED on dev.27 with the UFO theme**: `SSL - MEMORY ALLOCATION FAILED`, free 76 KB,
    largest block 33 KB, twice. Cause: after the web install restart, `fwAutoBoot()` started the download while the
    display task played the full boot show, and the UFO show bakes the 25 KB `ufoBig` first. CHECK from the menu is not
    affected (it starts long after the show freed the saucer); the spare passed because it was not on UFO, and the
    offline test called `fwAutoBoot()` directly, never running the display task's boot.
    Fixed in dev.29: `bootStart()` reads the request first (`fwAutoTake()`), sets `fwQuickBoot`, and the display task
    skips the boot show; no LED light show either (owner's request: a clean boot straight into the update screens).
    Verified on the board: web installs dev.29 -> dev.30 (UFO theme) and a test build -> dev.31 both worked.
  - 3 Normal sessions: on dev.33 and dev.34, logs clean (see the top of this section); the owner accepted them.
- Tools on this computer: Git for Windows installed with winget (not on PATH in the agent's shell: use
  `C:\Program Files\Git\cmd\git.exe`); clone needs `core.longpaths` (long working folder). Board = CP210x on COM5.
  Serial logged with .NET SerialPort, DTR/RTS low (no reset on open); script not in the repo.
  The ESP32 boot ROM's first line always shows as garbage at 115200; once a "GitHub DEV: running" line also arrived
  garbled at its start while WiFi came up (seen once, harmless so far).

## Where things stand (before the checklist session above)
- **`dev` = 1.1.0-dev.27** (commit c4e8ce4), built and offline-tested green on GitHub. It is on the owner's real board
  and working: they installed it with the unit's own CHECK (dev.25 -> dev.26 -> dev.27) and confirmed the MIDI fix.
- `main` is still v1.0.2. **Nothing goes to `main` until the owner says so.**
- The owner is now testing on a different computer with the board in its real location (with the rack and the MC6), plugged
  in over USB. The previous session's spare board and its scratch test scripts stayed on the other computer: there is
  no spare here, so anything tested on hardware is tested on the owner's only board. Ask before flashing it over USB;
  prefer updates the normal way (dev release + CHECK), and reading Serial (115200, Newline) is always fine.
- dev.23-27 in short: LED task + ETag in WiFi mode (page-load freeze fixed), mDNS paused during GitHub checks, GitHub
  answer read through a small buffer (empty-answer fix), LEDs one RMT channel per strip (5x faster), loop stack 10 KB,
  MIDI preset bursts shown once at their end (`viewStr`/`midiShow`, MIDI_SETTLE_MS 150). Details below and in CHANGELOG.

### Pre-release checklist (agreed with the owner; none of it done yet)
On the real board, with Serial open where useful:
1. Web page Install button (restart -> install with no confirm -> boots new version). Only verified on the spare so far.
2. Web page: every tab, save on each (names, colours, settings, assignments, groups), backup + restore. LEDs must keep
   pulsing while pages load and the board must not freeze. Reopening the page should be quick (304).
3. A long normal session: footswitches, exclusion groups, MC6 presets (including all-off), pages, themes. Check the LEDs
   look exactly as before (the LED driver changed in dev.26; the spare had no LEDs).
4. Power off/on a few times: settings, names, colours kept; boot animation right.
5. Settings > CHECK with nothing new: "up to date", left button cancels cleanly.
Then the release, only when the owner says go: merge `dev` into `main` (check how `build.yml` stamps and releases a
stable version first), confirm build + tests pass and v1.1.0 is published, then on the board switch the channel to
Stable and CHECK: it should offer 1.1.0 as SWITCH and install it. Boards still on 1.0.2 or older have no update checker:
they update with the file upload on their old web page (test that path on a board with 1.0.2 when one is available).

### How the last session worked (tools)
- Board build for checking compiles: arduino-cli with core esp32:esp32@3.3.12, fqbn
  `esp32:esp32:esp32:PartitionScheme=min_spiffs`, Adafruit NeoPixel 1.16.0, GFX Library for Arduino 1.7.0.
- Flashing a release .bin over USB: esptool, `boot_app0.bin` at 0xe000 and the app at 0x10000.
- Serial capture with DTR/RTS held low (opening the port then does not reset the board). Serial `k 1|2|12 [ms]` presses
  the buttons, bare `k` prints free memory / largest block / LED task stack; `p` prints status.
- Measurements came from a scratch copy of the firmware with extra counters (loop gaps, LED show time, frame time, stack
  high-water marks) added by script; never commit those.
- GitHub Actions logs need sign-in; anonymous API calls can read run status and annotations. 60 API calls/hour/IP.
- Pushing from Windows: git with `-c credential.gitHubAuthModes=device` (device-code sign-in). Commit messages via `-F file`.

## Spare-board session, 2026-12-13 (history; it supersedes "Open problem" below)
A spare ESP32 (same module, no screen/buttons/LEDs, CP210x on COM4) was used to test without touching the owner's board.
Core stays **3.3.12** (owner's decision after an A/B: 4.0.0 blocked the loop more, 28 s vs 10 s over 60 requests).
- **Freeze while the page loads: cause found.** `upServer.handleClient()` blocks while our handler *sends the reply*
  (receiving/parsing is ~3 ms). Sending the 23 KB page over WiFi took 0.3-4.8 s on the spare (good signal, -50 dBm;
  it varies a lot run to run). The LEDs are drawn from the same loop, so they stopped for that long. Memory was fine.
  Fixes, each measured on the spare:
  1. LED task (`ledTask`, started by `updateBegin`, WiFi mode only): LEDs' longest pause 24-30 ms during a 4.8 s send;
     same build without the task: pauses equal to the send time (up to 1450 ms).
  2. ETag (`upEtag`, version + build time) + `Cache-Control: no-cache`: repeat page loads get 304; browser transfer 300 B.
     In a 12-round run only the first full page send blocked the loop.
  3. The slow-request log now names the request and splits reply vs receiving, plus "LEDs longest pause".
  Not reproduced on the spare: minutes-long freezes (the owner's board has a screen task and maybe worse WiFi).
- **Web page GitHub check: was memory-marginal, now fixed.** With the web server running, the secure connection ran out
  of memory (`PK verify failed with error 0x10` = MPI_ALLOC_FAILED; one OOM abort inside the mDNS task). Fix: `GhMdnsPause`
  stops mDNS for the check (frees ~6 KB, largest block back to 47 KB): 4/4 and 6/6 checks passed.
  The LED task is paused during GitHub work (`ledHold`) and is NOT started at power-up: with it running alongside the
  secure connection, 1 of 4 checks worked, and the restart-and-install download failed (0x4290, memory).
- **Empty first answer from GitHub (seen on dev.23, 1-2 checks in 5): fixed after dev.23.** Logged read result -8 =
  HTTPC_ERROR_TOO_LESS_RAM: `writeToStream()` mallocs a buffer the size of the answer (3.7 KB) and gives up if the heap,
  fragmented by the open secure connection, has no such block. `ghReadBody()` now reads through a 256-byte stack buffer.
  On the spare after page loads: 10/10 checks, no empty answers, no retries.
- **Performance review (after dev.25), measured on the spare with a scratch build that counts loop gaps, frame times,
  stack high-water marks and the lowest free memory:**
  - LEDs: Adafruit's ESP32 `show()` keeps one RMT channel and re-creates it whenever the pin changes (esp.c), so three
    strips = three driver tear-downs per frame: 5-6 ms per update (15.8 ms in WiFi mode) plus heap churn. `stripShow()`
    gives each strip its own channel once and sends the same bytes with the same timing; `pushFrame` sends only strips
    that changed. Now 1.0 ms (all three), 0.5 ms (one). NOT visually verified: the spare has no LEDs.
  - Loop task stack: only 1.1 KB of 8 KB left in WiFi mode during the GitHub check (TLS runs on it). Now 10 KB
    (`SET_LOOP_TASK_STACK_SIZE`, must stay below the types) and `GhScan` buffers sized to their limits (1.2 KB -> 417 B):
    3.9 KB left. Display task stack 10 KB -> 6 KB (most used: 1.7 KB, AURORA boot). Lowest free memory in WiFi mode
    unchanged (40 -> 41 KB); 3/3 checks passed.
  - Display: animation speed is limited by the 40 MHz SPI link (waves: full-width strip every frame); AURORA (7 fps) also
    spends ~80 ms per frame on maths. Left as is: a faster SPI clock depends on the display wiring and the spare has no
    screen; speeding up AURORA pixel-identically means overlapping maths with sending (bigger change).
  - Footswitch -> rack: the rack string goes out before the LEDs and the screen; loop runs ~3,900 times a second.
- **GitHub's limit:** 60 requests/hour per network without sign-in. Heavy testing uses it up; Check then shows
  "GITHUB ANSWERED 403" for up to an hour. Not a firmware fault.
- **Web install button verified end to end on the spare**: check -> install -> restart -> download -> SHA-256 -> boots
  `1.1.0-dev.22`.
- Test aid: Serial `k 1|2|12 [ms]` presses buttons (also works in WiFi/update mode, where other commands are refused).
  Menu path to WiFi mode from boot: `k 12`, `k 1`, `k 1`, `k 2` (Settings), 8 x `k 1`, `k 2`.
- An endless repeated Serial line was seen once on a 4.0.0 build; never reproduced on 3.3.12 or 4.0.0 since.
- `dev` is both a branch and a tag name: use `git switch dev` / `refs/heads/dev`, not `git checkout dev`.
- Offline tests run on GitHub (`.github/workflows/test.yml`, any branch) and pass on dev.27.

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
- The newest dev build is **dev.27**, and it is on the owner's board (see "Where things stand").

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
Worked: installing from the unit's own screen (many builds in a row, up to dev.27), manual .bin upload, flicker "better"
after `WiFi.setSleep(false)`, dev.25 in normal use, the dev.27 MIDI preset fix with the MC6.
NOT verified on the real board: the web install button (restart + install); the full web page and freeze behaviour since
dev.23; the LED look after the dev.26 driver change over a long session. See the pre-release checklist.

## Solved (dev.23): the board froze while the web page loads (kept for history)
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
- 2026-12-14: a commit body said "deliberately not [skip ci]" and GitHub skipped the build: the marker counts anywhere
  in the message, even negated. Never write it in a commit that must build.
- 2026-12-14: told the owner to test a firmware fix in the restart-to-install path by installing the fixed build that
  way; the restart is done by the RUNNING firmware, so the fix only shows on the install after it.

## How the owner wants to work
- Test before anything goes to `main`; nothing is released as stable until they say so. Keep `dev` for tests.
- Be direct, say what is verified and what is not, no guessing in the owner's hardware time. Ask for the Serial output.
- The owner is frustrated by repeated flash-and-try rounds. Batch changes, prove them offline first, and give a short test list.
- Deferred (do not build unless asked): rack heartbeat/periodic resend,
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
