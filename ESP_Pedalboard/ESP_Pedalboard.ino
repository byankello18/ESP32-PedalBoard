// Pedalboard - footswitches, rack, LEDs, MIDI, display and menus (phase 2)
//
// RUN screen: five pages you scroll with the under-screen buttons (the last one is remembered across reboots):
//   1 animation, drawn by the theme: DEFAULT = waves, UFO = hyperspace, TUBE AMP = valves and VU meters,
//     AURORA = northern lights. A footswitch press or a MIDI change makes it jump, and a named pedal shows its name.
//   2 CHAIN (the pedals that are on, as flowing tags)   3 PEDALS (what is on each channel)
//   4 MIDI (program-change monitor)   5 SYSTEM (status)
//   (the info pages have no header, so they use the whole screen; they show page dots, the animation page does not)
// Boot: an intro that matches the theme, with a light show on all the LEDs (press a button to skip).
// Under-screen buttons (left to right as you look at the unit); their LEDs show what they do:
//   RUN:     both dim white = left/right scroll the run-screen pages, both together open the menu
//   MENUS:   left (blue) = next             right (green) = select / change
//   EDITORS: left (red)  = cancel / back    right (green) = save
//   Both buttons together = leave the menu immediately
// Menu: Assign footswitch, Unassign footswitch (custom mode only), Channel colours, Exclusion groups, Settings.
//   Assign: tap the footswitch you're assigning, then the footswitch whose NUMBER is the channel;
//           the screen shows "footswitch -> channel", then green = save (then pick its colour in per-channel colour mode).
//   Channel colours: tap a footswitch, step through the colours, save. Shown on its LED when the channel is ON
//           (needs LED COLORS = PER CHANNEL; saving a colour turns that on).
//   Settings: footswitch mode (1 to 1 or custom), brightness (1-7), ON colour, IDLE colour, LED COLORS (uniform or per
//           channel), IDLE glow (off/low/medium/high), MIDI channel, theme (DEFAULT, UFO, TUBE AMP, AURORA),
//           WIFI MODE, CHECK FOR UPDATES, FACTORY RESET (asks first; the saved WiFi network is kept).
//   CHECK FOR UPDATES: the unit joins the saved WiFi network, asks GitHub for the newest firmware (STABLE or DEV channel,
//           chosen on the web page) and shows current -> new. Left (red) = cancel, right (green) = install, then hold
//           both buttons for 3 seconds to confirm (any single press cancels). See pedal_github.h.
//   WIFI MODE: the unit joins your network and serves a web page (names for each channel, per-channel colours,
//           all the settings, switch assignments, exclusion groups, backup/restore, network and firmware update).
//
// Same model as the old Mega foot controller (v3.3.0):
//   * 24 channel states ('0'/'1') are sent to the rack as a 24-char string on every change
//   * footswitch -> channel mapping (swToCh) and exclusion groups are stored in flash
//   * turning a channel ON turns OFF every other channel that shares a group with it
//   * MIDI Program Change:  1-24 = channel ON, 31-54 = channel OFF, 0 = all off,
//                           100 = send state to the rack now
//                           a burst of these is sent to the rack once, at its end: at PC 100, at a footswitch press,
//                           or 150 ms after the last one (no PC 100 needed); the screen and LEDs show it then too,
//                           like one footswitch press (toast says MIDI)
//   * boot state is ALL OFF
// The display runs in its own task on core 0, so redraws never delay a footswitch press.
//
// Also still available: Serial Monitor commands (115200 baud, Newline) - type ? for the list.
//
// Hardware:
//   Footswitch shift registers: CLK=25, LATCH=26, right board data=34 (switches 1-12), left board data=35 (13-24)
//   LED data: GPIO4 right board, GPIO27 left board, GPIO19 = right button (J6) then left button (J7)
//   Buttons: button 1 (left) = GPIO32 / J7, button 2 (right) = GPIO13 / J6 (to GND when pressed)
//   MIDI in: GPIO33 (31250 baud)      Rack out: GPIO17 = TX2 (31250 baud, 24 chars, no newline)
//   Display (ST7796): SCL=18 SDA=23 DC=21 CS=5 RST=22
// Needs the "Adafruit NeoPixel" and "GFX Library for Arduino" libraries. NEEDS the 9V supply for the LEDs.
// Sketch folder must contain: ESP_Pedalboard.ino, display.h, pedal_update.h, pedal_github.h, AgencyFB_Text.h, logo.h
// Arduino IDE: Tools -> Partition Scheme -> "Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)" (needed for WiFi updates;
// saved settings are kept). Saved in flash (Preferences "pedal"): "cfg" settings, "names", "chcol" channel colours, WiFi login.
#include <Adafruit_NeoPixel.h>
#include <Preferences.h>

// Firmware version, shown on the menu, the SYSTEM page, the WiFi page and in the Serial Monitor at start-up.
//   1.0.0 = production      1.0.0RCn = release candidate      0.X.0 = major changes      0.0.X = minor changes (before 1.0.0)
//   Builds from the dev branch on GitHub get "-dev.<build number>" added to this (1.1.0-dev.12) by the build.
#define FW_VERSION "1.1.0"

// ---------------------------------------------------------------- Constants
#define NUM_SW      24
#define NUM_CH      24
#define NUM_GROUPS  6
#define UNASSIGNED  255
#define MASK(n)     (1UL << (n))

#define PIN_CLK         25
#define PIN_LATCH       26
#define PIN_DATA_LEFT   35
#define PIN_DATA_RIGHT  34
#define N_BITS          16

#define PIN_LED_RIGHT   4
#define PIN_LED_LEFT    27
#define PIN_LED_BTN     19
#define PIN_BTN1        32        // left button  (J7)
#define PIN_BTN2        13        // right button (J6)
#define LED_BTN1        1         // pixel index on the button LED chain (GPIO19): J6 = 0, J7 = 1
#define LED_BTN2        0
#define PIN_MIDI_RX     33
#define PIN_RACK_TX     17

#define DEBOUNCE_MS      60       // footswitches
#define BTN_DEBOUNCE_MS  30       // under-screen buttons
#define HOLD_MS          600      // hold the left button this long in a list menu to go back one screen
#define COMBO_MS         60       // pressing both buttons within this time counts as "both at once"
#define DEFAULT_BRIGHT   60       // 0..255 (brightness of a switch that is ON)
#define CONFIG_VERSION   2        // change this to wipe the stored config on next boot
#define BOOT_PEAK_MAX    140      // brightest the boot light show gets (0..255)
#define POWER_SETTLE_MS  1000     // wait after power-up before LEDs and screen draw current
#define BOOT_FADE_MS     700      // boot light show fades in over this long
static uint32_t bootLedT0 = 0;    // when the boot light show started

// Colours (r, g, b)
#define COL_HELD  255, 255, 255   // unassigned switch while held (dim white)
#define COL_BLUE  0, 80, 255      // button colours by purpose:  blue = next
#define COL_GREEN 0, 255, 60      //                             green = select / save
#define COL_RED   255, 0, 0       //                             red = cancel
#define COL_SELECT 0, 255, 60     // footswitch being assigned

// Selectable LED colours (ON colour and IDLE colour are each one of these)
#define N_PAL 10
const char *const PAL_NAME[N_PAL] = {"RED", "ORANGE", "YELLOW", "GREEN", "TEAL", "CYAN", "BLUE", "PURPLE", "PINK", "WHITE"};
const uint8_t PAL_RGB[N_PAL][3] = {{255, 0, 0}, {255, 70, 0}, {255, 190, 0}, {0, 255, 40}, {0, 255, 130},
                                   {0, 220, 255}, {0, 60, 255}, {140, 0, 255}, {255, 30, 120}, {255, 255, 255}};
#define PAL_BLUE 6
// Idle glow levels (raw LED value 0..255, not affected by brightness; LOW = 3 %)
const char *const IDLE_NAME[4] = {"OFF", "LOW", "MEDIUM", "HIGH"};
const uint8_t IDLE_RAW[4] = {0, 8, 20, 48};

// Physical layout as seen from above: left board = 24..13, right board = 12..1 (used by the boot light show)
const uint8_t LAYOUT[4][6] = {
  {24, 23, 22, 12, 11, 10},
  {21, 20, 19,  9,  8,  7},
  {18, 17, 16,  6,  5,  4},
  {15, 14, 13,  3,  2,  1}
};


// ---------------------------------------------------------------- Types (keep above all functions)
struct Config {
  uint8_t  version;
  uint8_t  swToCh[NUM_SW];     // footswitch index (0 = switch 1) -> channel index (255 = unassigned)
  uint32_t groups[NUM_GROUPS]; // bitmask of CHANNELS in each exclusion group
  uint8_t  brightness;
  uint8_t  idleGlow;           // 0 OFF, 1 LOW, 2 MEDIUM, 3 HIGH
  uint8_t  midiCh;             // 0 = any channel, 1..16
  uint8_t  mode;               // MODE_ONE_TO_ONE or MODE_CUSTOM
  uint8_t  onColor;            // index into PAL_*
  uint8_t  idleColor;          // index into PAL_*
  uint8_t  theme;              // THEME_* (DEFAULT, UFO, TUBE, AURORA) (fits in what used to be padding, so saved settings survive the update)
  uint8_t  page;               // run-screen page shown at power-up (PAGE_*)
};

enum { MODE_ONE_TO_ONE = 0, MODE_CUSTOM = 1 };
enum { THEME_UFO = 0, THEME_DEFAULT = 1, THEME_TUBE = 2, THEME_AURORA = 3 };     // stored values (UFO/DEFAULT keep theirs so saved settings survive)
#define N_THEMES 4
static const uint8_t THEME_ORDER[N_THEMES] = {THEME_DEFAULT, THEME_UFO, THEME_TUBE, THEME_AURORA};      // order in the menu and on the web page
static const char *const THEME_NAME[N_THEMES] = {"UFO", "DEFAULT", "TUBE AMP", "AURORA"};              // indexed by stored value
enum { PAGE_ANIM = 0, PAGE_CHAIN, PAGE_PEDALS, PAGE_MIDI, PAGE_SYS, N_PAGES };   // run-screen pages: the theme animation, then four info pages

struct Btn {
  uint8_t  pin;
  bool     down;
  bool     pressEv;       // true for one pass of loop() after an accepted press
  uint32_t lastChg;
};

enum { UI_RUN = 0, UI_MENU, UI_ASSIGN, UI_GROUPS, UI_GROUP_EDIT, UI_SETTINGS, UI_UPDATE, UI_COLOR, UI_RESET, UI_FW };
enum { UP_SETUP = 0, UP_JOINING, UP_READY, UP_UPLOADING, UP_DONE };      // WiFi mode states
enum { GK_SAME = 0, GK_UPDATE, GK_DOWNGRADE, GK_SWITCH };       // how the version on GitHub relates to the running one
enum { FW_JOIN = 0, FW_CHECK, FW_SAME, FW_AVAIL, FW_CONFIRM, FW_DOWNLOAD, FW_DONE, FW_ERR };   // CHECK FOR UPDATES states
enum { BC_NONE = 0, BC_BLUE, BC_GREEN, BC_RED, BC_WHITE };       // button colours = purpose

// What the WiFi mode screen shows (written by pedal_update.h, read by the display task).
struct UpdateUi {
  volatile uint8_t  state;               // UP_*
  char              ssid[34];            // network being joined / joined
  char              ip[20];              // address to open in a browser (or the setup hotspot's)
  char              msg[44];             // error / hint line
  volatile uint32_t kb;                  // KB uploaded so far
  volatile uint32_t totalKb;             // KB expected in total (0 = unknown, then no percentage is shown)
  volatile uint8_t  dl;                  // 1 = the transfer in progress is a GitHub download (screen says DOWNLOADING, not UPLOADING)
};

// What the CHECK FOR UPDATES screens show (written by pedal_github.h, read by the display task).
struct FwUi {
  volatile uint8_t  state;               // FW_*
  volatile uint8_t  kind;                // GK_*: how the new version relates to the running one
  uint8_t           chan;                // 0 STABLE, 1 DEV
  char              ssid[34];            // network being joined
  char              cur[28];             // running version
  char              nw[28];              // version found on GitHub
  char              msg[48];             // error / hint line
  char              detail[64];          // error: the underlying reason, when there is one
  uint16_t          heapKb, blockKb;     // error: free memory and its largest block, when the secure connection failed
  volatile uint32_t kb, totalKb;         // download progress
  volatile uint8_t  hold;                // confirm screen: 0..100 % of the 3 second hold
};

// Written by the main loop, read by the display task.
struct UiState {
  volatile uint8_t  mode;                // UI_*
  volatile uint8_t  cursor;              // selected row in list screens
  volatile uint8_t  step;                // assign: 0 = choose the footswitch, 1 = choose the channel; colours: 0 = choose the footswitch, 1 = choose the colour
  volatile uint8_t  group;               // group being edited (0..5)
  volatile int8_t   selSw;               // assign: footswitch index being assigned (-1 none)
  volatile int8_t   selCh;               // assign: channel index chosen (-1 none)
  volatile bool     unassign;            // assign screen is in "unassign" mode
  volatile uint8_t  pend;                // colour screen: colour being chosen (255 = default = ON colour)
  volatile uint8_t  toast;               // 1 = "SAVED" is showing
  volatile uint32_t mask;                // group editor: working copy of the group
  volatile uint32_t version;             // bumped on every change so the display knows to redraw
  volatile uint32_t pressCount;          // bumped on every footswitch press or MIDI change in RUN (the animation jumps)
  volatile uint8_t  bootStage;           // 0 = boot finished, 1..6 = part of the boot animation (display task -> LEDs)
  volatile uint8_t  bootProg;            // 0..255 progress within that part
  volatile uint32_t runOn;               // bit n = channel n+1 is ON (info pages)
  volatile uint8_t  page;                // run-screen page being shown (PAGE_*)
  volatile int16_t  pressX;              // x position on the screen of the last press / MIDI change (wave ripple)
  volatile int8_t   nameCh;              // channel of the last press (-1 none, 100 = came from MIDI), for the toast
  volatile bool     nameOn;              // ...and whether it was turned ON
  volatile uint32_t nameSeq;             // bumped every time the toast should show
  volatile uint32_t txCount;             // number of strings sent to the rack
  volatile bool     staged;              // channels changed by MIDI but not sent yet (waiting for PC 100)
  volatile bool     skipBoot;            // a button press asks the boot to end
  const char *volatile lbl[2];           // button labels (left, right)
  volatile uint8_t  col[2];              // button colours (BC_*)
  volatile bool     en[2];               // button enabled?
};

// The loop task's stack (core default 8 KB). The secure connection to GitHub (check / download) runs on it; measured on the
// spare board in WiFi mode only ~1.1 KB of the 8 KB was left at the deepest point. 10 KB leaves room if GitHub's certificate
// chain changes. (The display task's stack went from 10 KB to 6 KB in the same change, so memory overall still goes up.)
// This macro defines a function, so it must stay below the types (the IDE puts its generated prototypes before the first function).
SET_LOOP_TASK_STACK_SIZE(10 * 1024);

// Brightness steps (shown as 1..7; raw LED value 0..255)
#define N_BRIGHT 7
const uint8_t BRIGHT_STEPS[N_BRIGHT] = {10, 25, 40, 60, 100, 160, 255};
static uint8_t brightLevel(uint8_t raw) {                 // 1..7, nearest step (old saved values still map sensibly)
  uint8_t best = 0; int bd = 999;
  for (uint8_t k = 0; k < N_BRIGHT; k++) { int d = abs((int)BRIGHT_STEPS[k] - (int)raw); if (d < bd) { bd = d; best = k; } }
  return best + 1;
}

// ---------------------------------------------------------------- Globals
Adafruit_NeoPixel stripRight(12, PIN_LED_RIGHT, NEO_RGB + NEO_KHZ800);   // switches 1..12
Adafruit_NeoPixel stripLeft (12, PIN_LED_LEFT,  NEO_RGB + NEO_KHZ800);   // switches 13..24
Adafruit_NeoPixel stripBtn  (2,  PIN_LED_BTN,   NEO_GRB + NEO_KHZ800);   // J6 (right button) then J7 (left button)

Preferences prefs;
Config cfg;

char Str[NUM_CH];                  // channel states sent to the rack ('0' / '1')

// Shift-register bit position -> switch number on a board (1..12), 0 = unused input.
const uint8_t BIT_TO_SW[16] = {1, 2, 3, 4, 5, 6, 0, 0, 7, 8, 9, 10, 11, 12, 0, 0};

uint32_t held = 0;                 // accepted (debounced) switch state, bit i = switch i+1
uint32_t pressedEv = 0;                 // switches pressed this pass of loop() (debounced)
uint32_t lastChg[NUM_SW];

Btn btn1 = {PIN_BTN1, false, false, 0};     // left
Btn btn2 = {PIN_BTN2, false, false, 0};     // right
uint32_t vBtnUntil[2] = {0, 0};              // test aid: Serial "k" holds a button down (as if pressed) until this time
volatile uint32_t ledLastMs = 0, ledMaxGap = 0;  // WiFi mode: longest pause between LED redraws (printed with slow web requests)
volatile bool ledHold = false;                   // set while talking to GitHub: the LED task stays out of the way (see ledTask)

uint8_t  midiStatus = 0;           // running status
uint8_t  midiData[2];
uint8_t  midiN = 0;

uint32_t lastFrame[NUM_SW + 2];     // last colours sent to the LEDs, so show() is only called when something changed
float    ledRow[NUM_SW], ledCol[NUM_SW];   // where each switch LED sits (row 0 = top, col 0 = left), for the boot light show
bool     frameValid = false;

UiState  ui;
UpdateUi upUi;
FwUi     fwUi;

// Pedal name for each channel (set from the WiFi mode web page), shown on the CHAIN / PEDALS pages, the assign and group screens, and when a switch is pressed.
#define NAME_LEN 12
char chName[NUM_CH][NAME_LEN + 1];

// Last few MIDI program changes, for the MIDI info page (written by the main loop, read by the display task).
struct MidiLog { char line[5][24]; int16_t lastPc; uint32_t count; } midiLog = {{"", "", "", "", ""}, -1, 0};
char lastSent[NUM_CH];             // what the rack last received
char viewStr[NUM_CH];              // what the LEDs and the screen show: Str, except during a MIDI burst (see midiShow)
// Exclusion group names (web page; "gnames") and the tuner channel (web page; "tuner", 0 = none, else channel 1..24).
// Separate keys, so the saved config is untouched. The CHAIN page shows a group as one pedal; the tuner is left out of it.
char grpName[NUM_GROUPS][NAME_LEN + 1];
uint8_t tunerCh = 0;
// Tuner on (as shown): the CHAIN page shows the chain on hold and the LEDs of the pedals that are on pulse.
static inline bool tunerOn() { return tunerCh >= 1 && tunerCh <= NUM_CH && viewStr[tunerCh - 1] == '1'; }
uint32_t pageSaveAt = 0;           // page changes are written to flash a moment after the last press, not on every press
uint32_t toastUntil = 0;

volatile bool fwQuickBoot = false;                         // this power-up installs what the web page asked for: no boot show (set once, before the display task starts)
uint8_t fwChanSel = 0;                                    // firmware update channel: 0 = STABLE, 1 = DEV (saved as "fwchan"; changed on the web page)

// Per-channel LED colours: a separate blob so the main config is untouched. 255 = use the ON colour.
uint8_t colMode = 0;                                       // 0 = one uniform ON colour, 1 = each channel has its own
uint8_t chCol[NUM_CH];
void saveColors() { uint8_t b[1 + NUM_CH]; b[0] = colMode; memcpy(b + 1, chCol, NUM_CH); prefs.putBytes("chcol", b, sizeof(b)); }
void loadColors() {
  uint8_t b[1 + NUM_CH];
  memset(chCol, 255, sizeof(chCol)); colMode = 0;
  if (prefs.getBytesLength("chcol") == sizeof(b)) {
    prefs.getBytes("chcol", b, sizeof(b));
    colMode = b[0] ? 1 : 0;
    for (int c = 0; c < NUM_CH; c++) chCol[c] = (b[1 + c] < N_PAL) ? b[1 + c] : 255;
  }
}
// Palette index used for a channel's ON colour right now
uint8_t onColOf(uint8_t ch) { return (colMode && ch < NUM_CH && chCol[ch] < N_PAL) ? chCol[ch] : cfg.onColor; }

#include "display.h"      // needs cfg, Str, ui and the constants above
#include "pedal_update.h"  // WiFi mode: web page + firmware update (needs prefs, ui, upUi)
void uiGo(uint8_t mode, uint8_t cursor);
#include "pedal_github.h"  // firmware updates from GitHub: CHECK FOR UPDATES on the unit and the web page's Firmware tab

// ---------------------------------------------------------------- Config (flash)
void saveConfig() { prefs.putBytes("cfg", &cfg, sizeof(cfg)); }

// Keeps only what the display font can show nicely: A-Z (lower case becomes upper), 0-9, space and - & . + / # ! ' ( ) :
void cleanName(char *dst, const char *src) {
  int n = 0;
  for (; *src && n < NAME_LEN; src++) {
    char c = *src;
    if (c >= 'a' && c <= 'z') c -= 32;
    bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '&' || c == '.' ||
              c == '+' || c == '/' || c == '#' || c == '!' || c == '\'' || c == '(' || c == ')' || c == ':';
    if (!ok) continue;
    if (c == ' ' && n == 0) continue;                       // no leading spaces
    dst[n++] = c;
  }
  while (n > 0 && dst[n - 1] == ' ') n--;                   // no trailing spaces
  dst[n] = 0;
}
void saveNames() { prefs.putBytes("names", chName, sizeof(chName)); }
void loadNames() {
  memset(chName, 0, sizeof(chName));
  if (prefs.getBytesLength("names") == sizeof(chName)) prefs.getBytes("names", chName, sizeof(chName));
  for (int c = 0; c < NUM_CH; c++) { chName[c][NAME_LEN] = 0; char t[NAME_LEN + 1]; cleanName(t, chName[c]); strcpy(chName[c], t); }
}
void saveGroupNames() { prefs.putBytes("gnames", grpName, sizeof(grpName)); }
void saveTuner() { prefs.putUChar("tuner", tunerCh); }
void loadGroupNames() {
  memset(grpName, 0, sizeof(grpName));
  if (prefs.getBytesLength("gnames") == sizeof(grpName)) prefs.getBytes("gnames", grpName, sizeof(grpName));
  for (int g = 0; g < NUM_GROUPS; g++) { grpName[g][NAME_LEN] = 0; char t[NAME_LEN + 1]; cleanName(t, grpName[g]); strcpy(grpName[g], t); }
  tunerCh = prefs.getUChar("tuner", 0);
  if (tunerCh > NUM_CH) tunerCh = 0;
}

void loadDefaults() {
  memset(&cfg, 0, sizeof(cfg));
  cfg.version = CONFIG_VERSION;
  memset(cfg.swToCh, UNASSIGNED, sizeof(cfg.swToCh));       // custom mode starts blank
  cfg.brightness = DEFAULT_BRIGHT;
  cfg.idleGlow = 0;
  cfg.midiCh = 1;
  cfg.mode = MODE_ONE_TO_ONE;                               // footswitch N = channel N until you pick custom
  cfg.onColor = PAL_BLUE;
  cfg.idleColor = PAL_BLUE;
  cfg.theme = THEME_DEFAULT;                                // DEFAULT is the factory theme (also used by factory reset)
}

void loadConfig() {
  prefs.begin("pedal", false);
  if (prefs.getBytesLength("cfg") == sizeof(cfg)) {
    prefs.getBytes("cfg", &cfg, sizeof(cfg));
  } else {
    cfg.version = 0;
  }
  if (cfg.theme >= N_THEMES) cfg.theme = THEME_DEFAULT;
  if (cfg.page >= N_PAGES) cfg.page = PAGE_ANIM;
  if (cfg.version != CONFIG_VERSION) {
    loadDefaults();
    saveConfig();
    Serial.println("Config: no valid config found, defaults stored.");
  }
}

// ---------------------------------------------------------------- Pedal logic
void setChannel(uint8_t ch, bool on) {
  if (ch >= NUM_CH) return;
  if (on) {
    // turn off everything else that shares an exclusion group with this channel
    for (uint8_t g = 0; g < NUM_GROUPS; g++) {
      if (cfg.groups[g] & MASK(ch)) {
        for (uint8_t c = 0; c < NUM_CH; c++) {
          if (c != ch && (cfg.groups[g] & MASK(c))) Str[c] = '0';
        }
      }
    }
  }
  Str[ch] = on ? '1' : '0';
}

void allOff() {
  for (uint8_t c = 0; c < NUM_CH; c++) Str[c] = '0';
}

void sendToRack() {
  Serial2.write((const uint8_t *)Str, NUM_CH);
  memcpy(lastSent, Str, NUM_CH);
  ui.txCount = ui.txCount + 1;
  Serial.print("-> rack: ");
  Serial.write((const uint8_t *)Str, NUM_CH);
  Serial.println();
}

// Which channel a footswitch controls (255 = none): 1 to 1 mode, or the custom assignment.
uint8_t chOf(uint8_t sw) {
  return (cfg.mode == MODE_ONE_TO_ONE) ? sw : cfg.swToCh[sw];
}

void onSwitchPress(uint8_t sw) {
  uint8_t ch = chOf(sw);
  Serial.printf("Footswitch %u", sw + 1);
  if (ch >= NUM_CH) {
    Serial.println(" (unassigned)");
    return;
  }
  bool turnOn = (Str[ch] == '0');
  setChannel(ch, turnOn);
  Serial.printf(" -> channel %u %s\n", ch + 1, turnOn ? "ON" : "OFF");
  sendToRack();
}

// ---------------------------------------------------------------- MIDI
void midiLogAdd(uint8_t pc, const char *note) {         // newest line first
  for (int i = 4; i > 0; i--) memcpy(midiLog.line[i], midiLog.line[i - 1], 24);
  const char *what = "NO ACTION";
  char tmp[16];
  if (note) what = note;
  else if (pc == 0) what = "ALL OFF";
  else if (pc >= 1 && pc <= 24)  { snprintf(tmp, sizeof(tmp), "CH %u ON", pc); what = tmp; }
  else if (pc >= 31 && pc <= 54) { snprintf(tmp, sizeof(tmp), "CH %u OFF", pc - 30); what = tmp; }
  else if (pc == 100) what = "SEND TO RACK";
  snprintf(midiLog.line[0], 24, "PC %u  %s", pc, what);
  midiLog.lastPc = pc;
  midiLog.count++;
  ui.version = ui.version + 1;
}

// A change from MIDI looks the same on screen as a footswitch press: animation jump, ripple, name toast.
void uiJump(int ch) {
  int x = 240;
  if (ch >= 0) {
    for (uint8_t i = 0; i < NUM_SW; i++) if (chOf(i) == ch) { x = 40 + 80 * (int)ledCol[i]; break; }   // ripple starts at its footswitch
  }
  ui.nameCh = 100; ui.nameSeq = ui.nameSeq + 1;                   // toast says MIDI (several channels can change at once)
  ui.pressX = x;
  ui.pressCount = ui.pressCount + 1;
}

// A preset usually arrives as a burst (all off, then each channel on, then PC 100). The LEDs and the screen keep showing
// what they showed before until the burst ends, then show only the final state with one animation jump: the burst ends
// at PC 100, at a footswitch press, or when MIDI_SETTLE_MS pass with no further change (then it is also sent: midiSettle).
#define MIDI_SETTLE_MS 150
bool     midiHold = false;         // a burst is open: viewStr is not following Str
uint32_t midiLastAt = 0;           // when its last change arrived
int8_t   midiJumpCh = -1;          // channel of its last change (ripple position, -1 = centre)

void midiShow() {
  if (!midiHold) return;
  midiHold = false;
  memcpy(viewStr, Str, NUM_CH);
  uiJump(midiJumpCh);
}

void midiProgram(uint8_t pc) {
  midiLogAdd(pc, nullptr);
  Serial.printf("MIDI PC %u\n", pc);
  int8_t ch = -2;
  if (pc == 0)                    { allOff(); ch = -1; }
  else if (pc >= 1 && pc <= 24)   { setChannel(pc - 1, true);  ch = pc - 1; }
  else if (pc >= 31 && pc <= 54)  { setChannel(pc - 31, false); ch = pc - 31; }
  else if (pc == 100)             { sendToRack(); midiShow(); }
  if (ch != -2) { midiHold = true; midiLastAt = millis(); midiJumpCh = ch; }
}

uint8_t midiDataLen(uint8_t s) {
  switch (s & 0xF0) {
    case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: return 2;
    case 0xC0: case 0xD0: return 1;
  }
  return 0;
}

void pollMidi() {
  while (Serial1.available() > 0) {
    uint8_t b = Serial1.read();
    if (b >= 0xF8) continue;                         // realtime (clock etc.): ignore
    if (b & 0x80) {                                  // status byte
      if (b >= 0xF0) { midiStatus = 0; midiN = 0; continue; }
      midiStatus = b;
      midiN = 0;
      if (midiDataLen(midiStatus) == 0) midiStatus = 0;
    } else if (midiStatus) {                         // data byte (running status keeps midiStatus)
      midiData[midiN++] = b;
      if (midiN == midiDataLen(midiStatus)) {
        midiN = 0;
        bool chanOk = (cfg.midiCh == 0) || ((midiStatus & 0x0F) + 1 == cfg.midiCh);
        if ((midiStatus & 0xF0) == 0xC0 && chanOk) {
          if (ui.mode == UI_RUN) midiProgram(midiData[0]);
          else midiLogAdd(midiData[0], "IGNORED (MENU)");                                           // ignored while editing
        }
      }
    }
  }
}

// ---------------------------------------------------------------- Footswitch input
// Reads both boards at the same time (they share clock and latch).
void readBoards(uint16_t &left, uint16_t &right) {
  digitalWrite(PIN_CLK, LOW);
  digitalWrite(PIN_LATCH, LOW);
  delayMicroseconds(5);
  digitalWrite(PIN_LATCH, HIGH);
  delayMicroseconds(5);
  uint16_t l = 0, r = 0;
  for (int i = 0; i < N_BITS; i++) {
    l = (l << 1) | (digitalRead(PIN_DATA_LEFT) ? 1 : 0);
    r = (r << 1) | (digitalRead(PIN_DATA_RIGHT) ? 1 : 0);
    digitalWrite(PIN_CLK, HIGH);
    delayMicroseconds(5);
    digitalWrite(PIN_CLK, LOW);
    delayMicroseconds(5);
  }
  left = (uint16_t)~l;      // active low -> 1 = pressed
  right = (uint16_t)~r;
}

// Raw (undebounced) pressed mask, bit i = switch i+1 (1..24)
uint32_t readSwitches() {
  uint16_t l, r;
  readBoards(l, r);
  uint32_t m = 0;
  if (r != 0xFFFF) {                                 // all bits "pressed" = board unplugged: ignore it
    for (uint8_t b = 0; b < N_BITS; b++)
      if (((r >> b) & 1) && BIT_TO_SW[b]) m |= MASK(BIT_TO_SW[b] - 1);
  }
  if (l != 0xFFFF) {
    for (uint8_t b = 0; b < N_BITS; b++)
      if (((l >> b) & 1) && BIT_TO_SW[b]) m |= MASK(BIT_TO_SW[b] - 1 + 12);
  }
  return m;
}

// Press-and-release lockout: a change is accepted only if the switch has been quiet for DEBOUNCE_MS.
void updateInput() {
  uint32_t raw = readSwitches();
  uint32_t now = millis();
  pressedEv = 0;
  for (uint8_t i = 0; i < NUM_SW; i++) {
    bool r = (raw >> i) & 1;
    bool a = (held >> i) & 1;
    if (r != a && (now - lastChg[i]) >= DEBOUNCE_MS) {
      lastChg[i] = now;
      if (r) { held |= MASK(i);  pressedEv  |= MASK(i); }
      else   { held &= ~MASK(i); }
    }
  }
}

// Sets b.pressEv for one pass of loop() when the button has been pressed (debounced).
void updateBtn(Btn &b) {
  uint32_t now = millis();
  uint32_t vu = vBtnUntil[&b == &btn1 ? 0 : 1];
  bool raw = (digitalRead(b.pin) == LOW) || (vu && (int32_t)(vu - now) > 0);
  b.pressEv = false;
  if (raw != b.down && (now - b.lastChg) >= BTN_DEBOUNCE_MS) {
    b.lastChg = now;
    b.down = raw;
    if (raw) b.pressEv = true;
  }
}

// ---------------------------------------------------------------- LEDs
void initLayout() {
  for (uint8_t r = 0; r < 4; r++)
    for (uint8_t c = 0; c < 6; c++) { ledRow[LAYOUT[r][c] - 1] = r; ledCol[LAYOUT[r][c] - 1] = c; }
}

// level (0..255) scales a colour; any colour channel that is on never rounds down to zero
uint8_t lv(uint8_t c, uint8_t level) {
  if (!c || !level) return 0;
  uint16_t v = (uint16_t)c * level / 255;
  return v ? v : 1;
}
uint32_t mkCol(uint8_t r, uint8_t g, uint8_t b, uint8_t level) {
  return Adafruit_NeoPixel::Color(lv(r, level), lv(g, level), lv(b, level));
}
uint32_t palCol(uint8_t idx, uint8_t level) {
  return mkCol(PAL_RGB[idx][0], PAL_RGB[idx][1], PAL_RGB[idx][2], level);
}
uint8_t bscale(uint8_t base) {                       // button/indicator level that follows the brightness setting
  uint16_t v = (uint16_t)base * cfg.brightness / 255;
  return v < 6 ? 6 : v;
}
uint8_t idleLevel() {                                // idle glow is never brighter than an ON switch
  uint8_t v = IDLE_RAW[cfg.idleGlow & 3];
  return v > cfg.brightness ? cfg.brightness : v;
}

uint32_t btnColor(uint8_t c, bool en, bool down) {
  uint8_t level = !en ? 4 : bscale(down ? 255 : (c == BC_WHITE ? 45 : 90));   // dim = idle, full = pressed, tiny = not available
  switch (c) {
    case BC_BLUE:  return mkCol(COL_BLUE, level);
    case BC_GREEN: return mkCol(COL_GREEN, level);
    case BC_RED:   return mkCol(COL_RED, level);
    case BC_WHITE: return mkCol(255, 255, 255, level);
  }
  return 0;
}

// ---- boot light show: follows the stage the display task reports (saucer, beam, logo, landing, fade, hold).
// Alien green only, to match the UFO; it ends with a fade to black.
// Colour (0..1 per channel) for an LED at (row, col) right now
// DEFAULT theme intro: a white wipe opens from the middle, a white scan line sweeps left to right leaving your ON colour
// behind it, the whole board settles and breathes in the ON colour, then fades to black.
void bootColorDefault(float row, float col, float &r, float &g, float &b) {
  float p = ui.bootProg / 255.0f;
  float t = millis() / 1000.0f;
  float cr = PAL_RGB[cfg.onColor][0] / 255.0f, cg = PAL_RGB[cfg.onColor][1] / 255.0f, cb = PAL_RGB[cfg.onColor][2] / 255.0f;
  float w = 0, k = 0;                                                     // w = white amount, k = ON colour amount
  switch (ui.bootStage) {
    case 1: {
      float front = p * 3.4f, d = fabsf(col - 2.5f);
      if (d <= front) w = 0.2f + 0.7f * expf(-(front - d) * 1.4f);
      break;
    }
    case 2: {
      float pos = -1.0f + p * 7.0f;
      if (col < pos) k = 0.55f;
      w = 0.9f * expf(-(col - pos) * (col - pos) * 1.3f);
      break;
    }
    case 3: case 4: k = 0.55f + 0.08f * sinf(t * 3.0f - row * 0.6f); break;
    case 5: { float f = 1.0f - p; k = 0.55f * f * f; break; }
    default: break;
  }
  r = k * cr + w; g = k * cg + w; b = k * cb + w;
  if (r > 1) r = 1; if (g > 1) g = 1; if (b > 1) b = 1;
}

// TUBE AMP boot: the whole board warms up like valves heating (amber), holds with a flicker, fades.
void bootColorTube(float row, float col, float &r, float &g, float &b) {
  float p = ui.bootProg / 255.0f, t = millis() / 1000.0f, k = 0;
  switch (ui.bootStage) {
    case 1: k = p * 1.25f - col * 0.07f - row * 0.03f; if (k < 0) k = 0; if (k > 0.8f) k = 0.8f; break;
    case 2: case 3: k = 0.78f + 0.06f * sinf(t * 6.0f + col * 1.3f + row); break;
    case 4: { float f = 1.0f - p; k = 0.78f * f * f; break; }
    default: break;
  }
  r = k; g = k * 0.55f; b = k * 0.14f;
}
// AURORA boot: a full-spectrum northern-lights flow (green, cyan, blue, violet, pink) rolling across the board, with a shimmer.
void bootColorAurora(float row, float col, float &r, float &g, float &b) {
  static const float PAL[5][3] = {{0.10f, 1.00f, 0.45f}, {0.00f, 0.90f, 1.00f}, {0.20f, 0.35f, 1.00f}, {0.65f, 0.20f, 1.00f}, {1.00f, 0.25f, 0.75f}};
  float p = ui.bootProg / 255.0f, t = millis() / 1000.0f, k = 0;
  switch (ui.bootStage) {
    case 1: k = p; break;
    case 2: case 3: k = 1.0f; break;
    case 4: { float f = 1.0f - p; k = f * f; break; }
    default: break;
  }
  float pos = col * 0.8f + row * 0.5f - t * 1.3f;                     // position along the colour cycle
  static const uint8_t SEQ[8] = {0, 1, 2, 3, 4, 3, 2, 1};              // there and back, so pink never blends straight into green (grey)
  pos = pos - 8.0f * floorf(pos / 8.0f) ;
  int s0 = (int)pos; float f = pos - s0; if (s0 > 7) s0 = 7;
  int i0 = SEQ[s0], i1 = SEQ[(s0 + 1) & 7];
  float v = k * (0.62f + 0.38f * sinf(t * 2.3f + col * 0.9f + row * 0.6f));
  r = v * (PAL[i0][0] + (PAL[i1][0] - PAL[i0][0]) * f);
  g = v * (PAL[i0][1] + (PAL[i1][1] - PAL[i0][1]) * f);
  b = v * (PAL[i0][2] + (PAL[i1][2] - PAL[i0][2]) * f);
  if (r > 1) r = 1; if (g > 1) g = 1; if (b > 1) b = 1;
}

void bootColor(float row, float col, float &r, float &g, float &b) {
  if (cfg.theme == THEME_DEFAULT) { bootColorDefault(row, col, r, g, b); return; }
  if (cfg.theme == THEME_TUBE) { bootColorTube(row, col, r, g, b); return; }
  if (cfg.theme == THEME_AURORA) { bootColorAurora(row, col, r, g, b); return; }
  float p = ui.bootProg / 255.0f;
  float t = millis() / 1000.0f;
  const float ar = 0.08f, ag = 1.0f, ab = 0.35f;                          // alien green
  float v = 0;
  float white = 0;                                                        // how much of the colour is pushed toward white
  switch (ui.bootStage) {
    case 1: {                                                             // saucer slides in: a green comet sweeps left to middle
      float head = -1.0f + p * 3.6f;
      float d = head - col;
      if (d >= 0) v = 0.15f + 0.85f * expf(-d * 1.6f);
      break;
    }
    case 2: {                                                             // tractor beam grows downward through the middle
      float front = -0.5f + p * 5.0f;
      float wc = 1.0f - fabsf(col - 2.5f) / 3.2f;
      v = 0.12f;
      if (row <= front) v += wc * (row > front - 1.0f ? 1.0f : 0.55f);
      if (v > 1) v = 1;
      break;
    }
    case 3: {                                                             // logo materialises: a scan line sweeps down while the green brightens
      float pos = fmodf(t * 2.4f, 6.0f) - 1.0f;                           // a band of light travelling down the grid
      float dr = row - pos;
      float band = expf(-dr * dr * 2.2f);
      v = 0.2f + 0.45f * p + 0.45f * band;
      if (v > 1) v = 1;
      break;
    }
    case 4: {                                                             // landing flare: brightens, then settles
      v = 1.0f - 0.35f * p;
      break;
    }
    case 5: {                                                             // the beam fades, and so do the LEDs: smooth fade to black
      float k = 1.0f - p;
      v = 0.65f * k * k;
      break;
    }
    default: v = 0; break;                                                // hold: dark
  }
  if (white > 1) white = 1;
  r = v * (ar + (1.0f - ar) * white);
  g = v * (ag + (1.0f - ag) * white);
  b = v * (ab + (1.0f - ab) * white);
}

uint32_t bootLed(float row, float col) {
  float r, g, b;
  bootColor(row, col, r, g, b);
  float peak = cfg.brightness * 2.0f;
  if (peak < 60) peak = 60;
  if (peak > BOOT_PEAK_MAX) peak = BOOT_PEAK_MAX;
  uint32_t age = millis() - bootLedT0;                       // gentle fade-in softens the first current draw
  if (age < BOOT_FADE_MS) peak *= (float)age / BOOT_FADE_MS;
  r *= peak; g *= peak; b *= peak;
  return Adafruit_NeoPixel::Color((uint8_t)(r > 255 ? 255 : (r < 0 ? 0 : r)),
                                  (uint8_t)(g > 255 ? 255 : (g < 0 ? 0 : g)),
                                  (uint8_t)(b > 255 ? 255 : (b < 0 ? 0 : b)));
}

// Sending to the LED strips. Adafruit's show() keeps ONE RMT channel and moves it from pin to pin, freeing and creating the
// driver every time the pin changes: with three strips that is three times per frame, 5-6 ms per frame (up to 16 ms in WiFi
// mode) and constant memory churn while the secure connection to GitHub needs every block (measured on the spare board).
// Here each strip gets its own channel once and keeps it; the bits sent are exactly what show() sends (same pixel buffer,
// same 800 kHz timing). If a channel can't be set up, that strip falls back to the library's show().
static rmt_data_t ledSym[12 * 24];                   // longest strip: 12 pixels x 24 bits
static bool ledRmt[3] = {false, false, false};
static bool ledRmtFail[3] = {false, false, false};
static void stripShow(Adafruit_NeoPixel &s, uint8_t pin, uint8_t k) {
  if (!ledRmt[k] && !ledRmtFail[k]) {
    if (rmtInit(pin, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 10000000)) ledRmt[k] = true;   // 10 MHz: 0.1 us per tick
    else { ledRmtFail[k] = true; Serial.printf("LEDs: no RMT channel for pin %u, using the library\n", pin); }
  }
  if (!ledRmt[k]) { s.show(); return; }
  const uint8_t *p = s.getPixels();
  uint32_t nb = (uint32_t)s.numPixels() * 3, i = 0;
  if (nb > 12 * 3) nb = 12 * 3;
  for (uint32_t b = 0; b < nb; b++) {
    for (int bit = 7; bit >= 0; bit--, i++) {        // 1 = 0.8 us high, 0.4 us low; 0 = 0.4 us high, 0.8 us low (as the library)
      bool one = (p[b] >> bit) & 1;
      ledSym[i].level0 = 1; ledSym[i].duration0 = one ? 8 : 4;
      ledSym[i].level1 = 0; ledSym[i].duration1 = one ? 4 : 8;
    }
  }
  rmtWrite(pin, ledSym, nb * 8, RMT_WAIT_FOR_EVER);
}

void pushFrame(const uint32_t *frame) {              // sends a frame to the LEDs only if something changed, and only the strips that changed
  bool chR = !frameValid, chL = !frameValid, chB = !frameValid;
  for (uint8_t i = 0; i < 12; i++) { if (frame[i] != lastFrame[i]) chR = true; if (frame[12 + i] != lastFrame[12 + i]) chL = true; }
  if (frame[NUM_SW] != lastFrame[NUM_SW] || frame[NUM_SW + 1] != lastFrame[NUM_SW + 1]) chB = true;
  if (!chR && !chL && !chB) return;
  for (uint8_t i = 0; i < NUM_SW + 2; i++) lastFrame[i] = frame[i];
  frameValid = true;
  for (uint8_t i = 0; i < 12; i++) {
    stripRight.setPixelColor(i, frame[i]);
    stripLeft.setPixelColor(i, frame[12 + i]);
  }
  stripBtn.setPixelColor(0, frame[NUM_SW]);          // chain order is fixed by the wiring (J6 then J7)
  stripBtn.setPixelColor(1, frame[NUM_SW + 1]);
  if (chR) stripShow(stripRight, PIN_LED_RIGHT, 0);
  if (chL) stripShow(stripLeft, PIN_LED_LEFT, 1);
  if (chB) stripShow(stripBtn, PIN_LED_BTN, 2);
}

// WiFi mode: the main loop can wait seconds on the network while the web server sends the page, so a small task keeps
// the LEDs breathing on its own. It is only started when WiFi mode starts (which always ends with a restart): normal
// operation and CHECK FOR UPDATES run exactly as before, with the loop alone drawing the LEDs and the full memory
// (the secure download on the update screens needs every KB; with the task running from power-up it failed).
// The lock makes sure only one of them talks to the LED strips at a time.
// During the install download the task pauses (ledHold, see ghInstall). The web page's GitHub check no longer pauses it: the
// pause was for the LED library re-creating its RMT channel on every send (with the secure connection open, 1 of 4 checks
// worked on the spare); stripShow() now keeps one channel per strip, and without the task the LEDs stopped for the whole
// 2-3 s handshake on every check (real board, dev.30).
static SemaphoreHandle_t ledLock = nullptr;
void renderLedsNow();
void renderLeds() {
  if (ledLock && xSemaphoreTake(ledLock, 0) != pdTRUE) return;   // the other side is drawing this very moment: skip
  renderLedsNow();
  if (ledLock) xSemaphoreGive(ledLock);
}
static void ledTask(void *) {
  for (;;) {
    uint8_t m = ui.mode;
    if (!ui.bootStage && !ledHold && m == UI_UPDATE) renderLeds();
    vTaskDelay(pdMS_TO_TICKS(15));
  }
}
TaskHandle_t ledTaskH = nullptr;
void ledTaskStart() {
  if (ledTaskH) return;                                      // once per power-up (WiFi mode is left by restarting)
  ledLock = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(ledTask, "leds", 3072, NULL, 1, &ledTaskH, 1);   // core 1, same priority as the loop
}

void renderLedsNow() {
  uint32_t frame[NUM_SW + 2];
  if (ui.bootStage) {                                // boot light show
    static uint32_t lastBoot = 0;
    uint32_t now = millis();
    if (frameValid && now - lastBoot < 15) return;
    lastBoot = now;
    for (uint8_t i = 0; i < NUM_SW; i++) frame[i] = bootLed(ledRow[i], ledCol[i]);
    frame[NUM_SW + LED_BTN1] = bootLed(4.5f, 2.0f);
    frame[NUM_SW + LED_BTN2] = bootLed(4.5f, 3.0f);
    pushFrame(frame);
    return;
  }
  if (ui.mode == UI_UPDATE) {                        // WiFi mode: slow breathing, colour = what is happening
    { uint32_t now = millis(); if (ledLastMs && now - ledLastMs > ledMaxGap) ledMaxGap = now - ledLastMs; ledLastMs = now; }
    float br = 0.30f + 0.70f * (0.5f + 0.5f * sinf(millis() / 1000.0f * (upUi.state == UP_UPLOADING ? 6.0f : 2.0f)));
    uint8_t lvl = (uint8_t)(cfg.brightness * br);
    uint32_t c;
    switch (upUi.state) {
      case UP_READY:     c = palCol(cfg.onColor, lvl); break;
      case UP_UPLOADING: c = mkCol(255, 255, 255, lvl); break;
      case UP_DONE:      c = mkCol(COL_GREEN, lvl); break;
      default:           c = mkCol(255, 120, 0, lvl); break;       // setup / joining = amber
    }
    for (uint8_t i = 0; i < NUM_SW; i++) frame[i] = c;
    frame[NUM_SW + LED_BTN1] = btnColor(ui.col[0], ui.en[0], btn1.down);
    frame[NUM_SW + LED_BTN2] = btnColor(ui.col[1], ui.en[1], btn2.down);
    pushFrame(frame);
    return;
  }
  if (ui.mode == UI_FW) {                            // CHECK FOR UPDATES: breathing like WiFi mode, colour = what is happening
    float br = 0.30f + 0.70f * (0.5f + 0.5f * sinf(millis() / 1000.0f * (fwUi.state == FW_DOWNLOAD ? 6.0f : 2.0f)));
    uint8_t lvl = (uint8_t)(cfg.brightness * br);
    uint32_t c;
    switch (fwUi.state) {
      case FW_SAME:
      case FW_AVAIL:    c = palCol(cfg.onColor, lvl); break;
      case FW_CONFIRM:  c = mkCol(255, 120, 0, lvl); break;
      case FW_DOWNLOAD: c = mkCol(255, 255, 255, lvl); break;
      case FW_DONE:     c = mkCol(COL_GREEN, lvl); break;
      case FW_ERR:      c = mkCol(COL_RED, lvl); break;
      default:          c = mkCol(255, 120, 0, lvl); break;        // joining / checking = amber
    }
    for (uint8_t i = 0; i < NUM_SW; i++) frame[i] = c;
    frame[NUM_SW + LED_BTN1] = btnColor(ui.col[0], ui.en[0], btn1.down);
    frame[NUM_SW + LED_BTN2] = btnColor(ui.col[1], ui.en[1], btn2.down);
    pushFrame(frame);
    return;
  }
  uint8_t onLv = cfg.brightness, idLv = idleLevel();
  uint32_t onCol = palCol(cfg.onColor, onLv);
  uint32_t idleCol = palCol(cfg.idleColor, idLv);
  uint32_t heldCol = mkCol(COL_HELD, bscale(120));
  uint32_t selCol = mkCol(COL_SELECT, onLv);
  uint8_t mode = ui.mode;
  bool hold = (mode == UI_RUN) && tunerOn();          // tuner on: the pedals that are on are "on hold" and pulse (any page)
  static bool wasHold = false;
  static uint32_t holdT0 = 0;
  if (hold && !wasHold) holdT0 = millis();             // the pulse starts at full brightness when the tuner goes on (no jump)
  wasHold = hold;
  uint8_t holdLv = onLv;
  if (hold) holdLv = onLv - (uint8_t)(onLv * 0.88f * (0.5f - 0.5f * cosf((millis() - holdT0) * (2.0f * 3.14159f / 1600.0f))));   // exactly onLv at the start
  for (uint8_t i = 0; i < NUM_SW; i++) {
    uint8_t ch = chOf(i);
    bool isHeld = (held >> i) & 1;
    uint32_t c = isHeld ? heldCol : 0;
    switch (mode) {
      case UI_RUN:
        if (ch < NUM_CH) {                                            // unassigned = lit only while held
          uint8_t lv = (hold && ch != tunerCh - 1) ? holdLv : onLv;   // the tuner itself stays steady
          c = (viewStr[ch] == '1') ? palCol(colMode ? onColOf(ch) : cfg.onColor, lv) : idleCol;
        }
        break;
      case UI_ASSIGN:
        if (i == ui.selSw) c = selCol;                                // the footswitch being assigned
        else if (!ui.unassign && ui.step == 1 && i == ui.selCh) c = onCol;   // the footswitch whose number is the channel
        break;
      case UI_GROUP_EDIT:
        if (ch < NUM_CH && ((ui.mask >> ch) & 1)) c = onCol;         // members of the group
        break;
      case UI_SETTINGS:                                               // live preview of the colour/glow being changed
        if (ui.cursor == 1 || ui.cursor == 2) c = onCol;
        else if (ui.cursor == 3 || ui.cursor == 5) c = idleCol;
        else if (ui.cursor == 4 && ch < NUM_CH) c = palCol(colMode ? onColOf(ch) : cfg.onColor, onLv);      // LED COLORS preview
        break;
      case UI_COLOR:
        if (ch < NUM_CH && i != ui.selSw) c = idleCol;
        if (ui.step == 1 && i == ui.selSw) c = palCol(ui.pend < N_PAL ? ui.pend : cfg.onColor, onLv);
        break;
    }
    frame[i] = c;
  }
  frame[NUM_SW + LED_BTN1] = btnColor(ui.col[0], ui.en[0], btn1.down);
  frame[NUM_SW + LED_BTN2] = btnColor(ui.col[1], ui.en[1], btn2.down);
  pushFrame(frame);
}

void applyBrightness() {                             // brightness is applied per colour above; the strips stay at full
  stripRight.setBrightness(255);
  stripLeft.setBrightness(255);
  stripBtn.setBrightness(255);
  frameValid = false;
}

// ---------------------------------------------------------------- Menu / UI logic
void uiBump() { ui.version = ui.version + 1; }

void setBtns(const char *l0, uint8_t c0, bool e0, const char *l1, uint8_t c1, bool e1) {
  ui.lbl[0] = l0; ui.col[0] = c0; ui.en[0] = e0;
  ui.lbl[1] = l1; ui.col[1] = c1; ui.en[1] = e1;
}

// Button labels/colours for the current screen.
void uiLabels() {
  switch (ui.mode) {
    case UI_RUN:        setBtns("MENU", BC_WHITE, true, "MENU", BC_WHITE, true); break;     // either button opens the menu
    case UI_MENU:       setBtns("NEXT", BC_BLUE, true, "SELECT", BC_GREEN, !(ui.cursor <= 1 && cfg.mode == MODE_ONE_TO_ONE)); break;
    case UI_GROUPS:     setBtns("NEXT", BC_BLUE, true, ui.cursor == 6 ? "BACK" : "EDIT", BC_GREEN, true); break;
    case UI_SETTINGS:   setBtns("NEXT", BC_BLUE, true, ui.cursor == 11 ? "BACK" : (ui.cursor == 8 ? "START" : (ui.cursor == 9 ? "CHECK" : (ui.cursor == 10 ? "RESET" : "CHANGE"))), BC_GREEN, true); break;
    case UI_UPDATE:     setBtns("FORGET", BC_RED, true, nullptr, BC_NONE, false); break;
    case UI_FW:         fwLabels(); break;
    case UI_ASSIGN:
      if (ui.step == 0) setBtns("BACK", BC_RED, true, nullptr, BC_NONE, false);
      else              setBtns("CANCEL", BC_RED, true, "SAVE", BC_GREEN, ui.unassign || ui.selCh >= 0);
      break;
    case UI_RESET:      setBtns("CANCEL", BC_BLUE, true, "RESET", BC_RED, true); break;
    case UI_COLOR:
      if (ui.step == 0) setBtns("BACK", BC_RED, true, nullptr, BC_NONE, false);
      else              setBtns("COLOR", BC_BLUE, true, "SAVE", BC_GREEN, true);
      break;
    case UI_GROUP_EDIT: setBtns("CANCEL", BC_RED, true, "SAVE", BC_GREEN, true); break;
  }
}

static bool menuRowOn(uint8_t i) { return !(i <= 1 && cfg.mode == MODE_ONE_TO_ONE); }   // assign/unassign need custom mode

void uiGo(uint8_t mode, uint8_t cursor) {
  if (mode == UI_MENU) while (!menuRowOn(cursor)) cursor = (cursor + 1) % 6;            // never land on a greyed row
  ui.mode = mode;
  ui.cursor = cursor;
  ui.step = 0;
  ui.selSw = -1;
  ui.selCh = -1;
  ui.toast = 0;
  uiLabels();
  uiBump();
}

// Everything back to how it left the factory: settings, names, colours, assignments, groups. The saved WiFi network is kept.
void factoryReset() {
  loadDefaults(); saveConfig();
  memset(chName, 0, sizeof(chName)); saveNames();
  memset(grpName, 0, sizeof(grpName)); saveGroupNames();
  tunerCh = 0; saveTuner();
  colMode = 0; memset(chCol, 255, sizeof(chCol)); saveColors();
  ui.page = cfg.page;
  allOff(); applyBrightness(); sendToRack();
  frameValid = false;
  Serial.println("Factory reset done.");
}

void uiRefresh() { uiLabels(); uiBump(); }

void changeSetting(uint8_t i) {
  switch (i) {
    case 0: cfg.mode = (cfg.mode == MODE_ONE_TO_ONE) ? MODE_CUSTOM : MODE_ONE_TO_ONE; break;
    case 1: cfg.brightness = BRIGHT_STEPS[brightLevel(cfg.brightness) % N_BRIGHT]; break;   // next level, wraps 7 -> 1
    case 2: cfg.onColor = (cfg.onColor + 1) % N_PAL; break;
    case 3: cfg.idleColor = (cfg.idleColor + 1) % N_PAL; break;
    case 4: colMode = colMode ? 0 : 1; saveColors(); break;
    case 5: cfg.idleGlow = (cfg.idleGlow + 1) % 4; break;
    case 6: cfg.midiCh = (cfg.midiCh + 1) % 17; break;
    case 7: { uint8_t k = 0; for (uint8_t i = 0; i < N_THEMES; i++) if (THEME_ORDER[i] == cfg.theme) k = i; cfg.theme = THEME_ORDER[(k + 1) % N_THEMES]; break; }
  }
  frameValid = false;
  saveConfig();
  uiBump();
}

void uiPage(int dir) {                           // run screen: scroll to another page, remembered across reboots
  ui.page = (ui.page + N_PAGES + dir) % N_PAGES;
  cfg.page = ui.page;
  pageSaveAt = millis() + 1500;
  if (!pageSaveAt) pageSaveAt = 1;
  uiBump();
}

void uiLeft() {                                  // left button (blue / red)
  switch (ui.mode) {
    case UI_RUN:       uiPage(-1); break;
    case UI_MENU:      do ui.cursor = (ui.cursor + 1) % 6; while (!menuRowOn(ui.cursor)); uiRefresh(); break;
    case UI_GROUPS:    ui.cursor = (ui.cursor + 1) % 7; uiRefresh(); break;
    case UI_SETTINGS:  ui.cursor = (ui.cursor + 1) % 12; uiRefresh(); break;
    case UI_ASSIGN:
      if (ui.step == 0) uiGo(UI_MENU, ui.unassign ? 1 : 0);
      else { ui.step = 0; ui.selSw = -1; ui.selCh = -1; uiRefresh(); }          // cancel this assignment
      break;
    case UI_GROUP_EDIT: uiGo(UI_GROUPS, ui.group); break;                        // cancel, nothing saved
    case UI_RESET: uiGo(UI_SETTINGS, 10); break;                                   // cancel
    case UI_COLOR:
      if (ui.step == 0) uiGo(UI_MENU, 2);
      else { ui.pend = (ui.pend >= N_PAL) ? 0 : (ui.pend + 1 >= N_PAL ? 255 : ui.pend + 1); uiRefresh(); }   // next colour: default, then the palette
      break;
  }
}

void uiBack() {                                  // left button held: back one screen
  switch (ui.mode) {
    case UI_MENU:     uiGo(UI_RUN, 0); break;
    case UI_GROUPS:   uiGo(UI_MENU, 3); break;
    case UI_SETTINGS: uiGo(UI_MENU, 4); break;
  }
}

void uiRight() {                                 // right button (green)
  switch (ui.mode) {
    case UI_RUN: uiPage(+1); break;                 // scroll the run screen (both buttons together open the menu)
    case UI_MENU:
      switch (ui.cursor) {
        case 0: if (cfg.mode == MODE_CUSTOM) { ui.unassign = false; uiGo(UI_ASSIGN, 0); } break;   // assigning needs custom mode
        case 1: if (cfg.mode == MODE_CUSTOM) { ui.unassign = true;  uiGo(UI_ASSIGN, 0); } break;
        case 2: uiGo(UI_COLOR, 0); break;
        case 3: uiGo(UI_GROUPS, 0); break;
        case 4: uiGo(UI_SETTINGS, 0); break;
        case 5: uiGo(UI_RUN, 0); break;
      }
      break;
    case UI_GROUPS:
      if (ui.cursor < NUM_GROUPS) {
        ui.group = ui.cursor;
        ui.mask = cfg.groups[ui.cursor];
        uiGo(UI_GROUP_EDIT, 0);
      } else uiGo(UI_MENU, 3);
      break;
    case UI_SETTINGS:
      if (ui.cursor == 11) uiGo(UI_MENU, 4);
      else if (ui.cursor == 10) uiGo(UI_RESET, 0);                             // FACTORY RESET: asks first
      else if (ui.cursor == 9) { uiGo(UI_FW, 0); fwBegin(); }                  // CHECK FOR UPDATES: joins WiFi, asks GitHub (pedal_github.h)
      else if (ui.cursor == 8) { uiGo(UI_UPDATE, 0); updateBegin(); }          // WIFI MODE: leaves normal operation until you exit (restart)
      else changeSetting(ui.cursor);
      uiLabels();
      break;
    case UI_ASSIGN:
      if (ui.step == 1 && (ui.unassign || ui.selCh >= 0)) {
        cfg.swToCh[ui.selSw] = ui.unassign ? UNASSIGNED : (uint8_t)ui.selCh;
        saveConfig();
        if (ui.unassign) Serial.printf("Saved: footswitch %d unassigned\n", ui.selSw + 1);
        else             Serial.printf("Saved: footswitch %d -> channel %d\n", ui.selSw + 1, ui.selCh + 1);
        if (colMode && !ui.unassign) {                           // per-channel colours: pick this channel's colour next
          int8_t sw = ui.selSw, ch = ui.selCh;
          uiGo(UI_COLOR, 0);
          ui.selSw = sw; ui.selCh = ch; ui.pend = chCol[ch]; ui.step = 1;
          uiRefresh();
          break;
        }
        ui.step = 0; ui.selSw = -1; ui.selCh = -1;
        ui.toast = 1;
        toastUntil = millis() + 1400;
        uiRefresh();
      }
      break;
    case UI_RESET: factoryReset(); uiGo(UI_RUN, 0); break;
    case UI_COLOR:
      if (ui.step == 1 && ui.selCh >= 0) {
        chCol[ui.selCh] = ui.pend;
        if (ui.pend < N_PAL) colMode = 1;                        // choosing a colour turns per-channel colours on
        saveColors();
        Serial.printf("Saved: channel %d colour %s\n", ui.selCh + 1, ui.pend < N_PAL ? PAL_NAME[ui.pend] : "DEFAULT");
        ui.step = 0; ui.selSw = -1; ui.selCh = -1;
        ui.toast = 1;
        toastUntil = millis() + 1400;
        uiRefresh();
      }
      break;
    case UI_GROUP_EDIT:
      cfg.groups[ui.group] = ui.mask;
      saveConfig();
      Serial.printf("Saved group %d\n", ui.group + 1);
      uiGo(UI_GROUPS, ui.group);
      break;
  }
}

// A footswitch was pressed while a menu is open.
void uiSwitch(uint8_t sw) {
  if (ui.mode == UI_ASSIGN) {
    if (ui.step == 0) { ui.selSw = sw; ui.selCh = -1; ui.step = 1; ui.toast = 0; }
    else if (ui.unassign) ui.selSw = sw;                         // pick a different footswitch to unassign
    else ui.selCh = sw;                                          // footswitch N = channel N
    uiRefresh();
  } else if (ui.mode == UI_COLOR) {
    uint8_t ch = chOf(sw);
    if (ch < NUM_CH) { ui.selSw = sw; ui.selCh = ch; ui.pend = chCol[ch]; ui.step = 1; ui.toast = 0; uiRefresh(); }
  } else if (ui.mode == UI_GROUP_EDIT) {
    uint8_t ch = chOf(sw);
    if (ch < NUM_CH) { ui.mask = ui.mask ^ MASK(ch); uiRefresh(); }
  }
}

// ---------------------------------------------------------------- Serial Monitor commands
void printHelp() {
  Serial.println("Commands (115200 baud, Newline):");
  Serial.println("  p                 print state, mapping and groups");
  Serial.println("  m <sw> <ch>       custom mode: map footswitch sw (1-24) to channel ch (1-24); ch 0 = unassign");
  Serial.println("  g <n> [ch ...]    set exclusion group n (1-6) to the listed channels; no list = clear it");
  Serial.println("  t <ch> <0|1>      turn channel ch off/on (as if pressed) and send");
  Serial.println("  a                 all off and send");
  Serial.println("  s                 send the current state to the rack");
  Serial.println("  b <0-255>         LED brightness");
  Serial.println("  i <0-3>           idle glow: 0 off, 1 low, 2 medium, 3 high");
  Serial.println("  c <0-16>          MIDI channel (0 = any)");
  Serial.println("  x                 factory reset: settings, names, colours, map and groups back to defaults (WiFi login is kept)");
  Serial.println("  k <1|2|12> [ms]   press the left (1), right (2) or both (12) buttons for ms (default 150); k alone = show mode/cursor");
}

void printStatus() {
  Serial.print("State:   ");
  Serial.write((const uint8_t *)Str, NUM_CH);
  Serial.println();
  Serial.printf("Mode:    %s\n", cfg.mode == MODE_ONE_TO_ONE ? "1 to 1 (footswitch N = channel N)" : "custom");
  Serial.print("Map:     ");
  for (uint8_t i = 0; i < NUM_SW; i++) {
    uint8_t ch = chOf(i);
    if (ch < NUM_CH) Serial.printf("%u>%u ", i + 1, ch + 1);
    else             Serial.printf("%u>- ", i + 1);
  }
  Serial.println();
  for (uint8_t g = 0; g < NUM_GROUPS; g++) {
    Serial.printf("Group %u: ", g + 1);
    bool any = false;
    for (uint8_t c = 0; c < NUM_CH; c++)
      if (cfg.groups[g] & MASK(c)) { Serial.printf("%u ", c + 1); any = true; }
    if (!any) Serial.print("(empty)");
    Serial.println();
  }
  Serial.printf("Brightness %u, ON colour %s, idle colour %s, idle glow %s, MIDI channel %u\n",
                cfg.brightness, PAL_NAME[cfg.onColor], PAL_NAME[cfg.idleColor], IDLE_NAME[cfg.idleGlow & 3], cfg.midiCh);
}

void handleCommand(char *line) {
  char *cmd = strtok(line, " \t");
  if (!cmd) return;
  char *a1 = strtok(NULL, " \t");
  char *a2 = strtok(NULL, " \t");
  if ((ui.mode == UI_UPDATE || ui.mode == UI_FW) && cmd[0] != 'k' && cmd[0] != '?') { Serial.println("WiFi/update mode: only k works here"); return; }
  switch (cmd[0]) {
    case '?': printHelp(); break;
    case 'k': {
      if (!a1) {
        extern TaskHandle_t ledTaskH;
        Serial.printf("mode %u cursor %u, free memory %u KB, largest block %u KB, LED task stack unused %u bytes\n", (unsigned)ui.mode, (unsigned)ui.cursor,
                      (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMaxAllocHeap() / 1024), ledTaskH ? (unsigned)uxTaskGetStackHighWaterMark(ledTaskH) : 0u);
        break;
      }
      uint32_t ms = a2 ? (uint32_t)constrain(atoi(a2), 50, 10000) : 150, until = millis() + ms;
      bool l = strchr(a1, '1') != nullptr, r = strchr(a1, '2') != nullptr;
      if (!l && !r) { Serial.println("usage: k <1|2|12> [ms]"); break; }
      if (l) vBtnUntil[0] = until;
      if (r) vBtnUntil[1] = until;
      Serial.printf("k: %s%s for %lu ms\n", l ? "left " : "", r ? "right" : "", (unsigned long)ms);
      break;
    }
    case 'p': printStatus(); break;
    case 'a': allOff(); sendToRack(); break;
    case 's': sendToRack(); break;
    case 'x':
      factoryReset();
      Serial.println("Settings reset to defaults.");
      break;
    case 'm': {
      int sw = a1 ? atoi(a1) : 0, ch = a2 ? atoi(a2) : -1;
      if (sw < 1 || sw > NUM_SW || ch < 0 || ch > NUM_CH) { Serial.println("usage: m <1-24> <0-24>"); break; }
      cfg.swToCh[sw - 1] = (ch == 0) ? UNASSIGNED : ch - 1;
      saveConfig();
      Serial.printf("Footswitch %d -> %s\n", sw, ch ? "channel set" : "unassigned");
      break;
    }
    case 'g': {
      int n = a1 ? atoi(a1) : 0;
      if (n < 1 || n > NUM_GROUPS) { Serial.println("usage: g <1-6> [channels...]"); break; }
      uint32_t mask = 0;
      char *tok = a2;
      while (tok) {
        int ch = atoi(tok);
        if (ch >= 1 && ch <= NUM_CH) mask |= MASK(ch - 1);
        tok = strtok(NULL, " \t");
      }
      cfg.groups[n - 1] = mask;
      saveConfig();
      Serial.printf("Group %d saved\n", n);
      break;
    }
    case 't': {
      int ch = a1 ? atoi(a1) : 0, on = a2 ? atoi(a2) : 0;
      if (ch < 1 || ch > NUM_CH) { Serial.println("usage: t <1-24> <0|1>"); break; }
      setChannel(ch - 1, on != 0);
      sendToRack();
      break;
    }
    case 'b': if (a1) { cfg.brightness = constrain(atoi(a1), 0, 255); saveConfig(); applyBrightness(); } break;
    case 'i': if (a1) { cfg.idleGlow = constrain(atoi(a1), 0, 3); saveConfig(); frameValid = false; } break;
    case 'c': if (a1) { cfg.midiCh = constrain(atoi(a1), 0, 16); saveConfig(); } break;
    default: Serial.println("Unknown command, type ?"); break;
  }
}

void pollSerialCommands() {
  static char buf[96];
  static uint8_t n = 0;
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (n) { buf[n] = 0; handleCommand(buf); n = 0; }
    } else if (n < sizeof(buf) - 1) {
      buf[n++] = c;
    }
  }
}

// A MIDI burst is over without PC 100 (MIDI_SETTLE_MS with no change, or a menu was opened): show it, and send it to the
// rack once. PC 100 still sends at once (the MC6 presets end with it); this is for presets without it. The wait is longer
// than the gaps inside a preset (up to ~70 ms measured from the owner's MC6), so a preset is never sent half-done.
void midiSettle() {
  midiShow();
  if (memcmp(Str, lastSent, NUM_CH) != 0) {
    Serial.printf("MIDI: %u ms without a change, sending\n", (unsigned)MIDI_SETTLE_MS);
    sendToRack();
  }
}

// Hands the info pages what they need (which channels are on, whether MIDI changes are waiting to be sent).
void uiRunSync() {
  if (midiHold && (ui.mode != UI_RUN || millis() - midiLastAt >= MIDI_SETTLE_MS)) midiSettle();
  if (!midiHold) memcpy(viewStr, Str, NUM_CH);
  uint32_t on = 0;
  for (uint8_t c = 0; c < NUM_CH; c++) if (viewStr[c] == '1') on |= MASK(c);
  bool st = memcmp(viewStr, lastSent, NUM_CH) != 0;
  if (ui.runOn != on || ui.staged != st) { ui.runOn = on; ui.staged = st; uiBump(); }
}

// End of power-up. Normally: boot show (LEDs and screen), then the run screen. When the web page asked for an install:
// straight to the update screens, no boot show. The show runs on the display task at the same time as the install and
// holds memory the secure download needs (the UFO theme bakes its 25 KB saucer for it: largest free block 33 KB, too small).
void bootStart() {
  fwQuickBoot = fwAutoTake();                                // pedal_github.h; must be known before the display task starts
  ui.page = cfg.page;                                        // also for the run screen after a failed install
  if (fwQuickBoot) {
    ui.bootStage = 0;                                        // no LED light show
    uiGo(UI_FW, 0);
  } else {
    uiGo(UI_RUN, 0);
    ui.bootStage = 1;                                       // LEDs start the boot light show right away
    ui.bootProg = 0;
    bootLedT0 = millis();
  }
  renderLeds();
  displayStart();                                            // boot animation (unless fwQuickBoot), then the current screen
  if (fwQuickBoot) fwBegin();                                // join WiFi, check, and install the version the page showed
}

// ---------------------------------------------------------------- Arduino
void setup() {
  pinMode(PIN_LED_RIGHT, OUTPUT); digitalWrite(PIN_LED_RIGHT, LOW);   // hold the LED data lines low right away so
  pinMode(PIN_LED_LEFT,  OUTPUT); digitalWrite(PIN_LED_LEFT,  LOW);   // they cannot float and be read as data
  pinMode(PIN_LED_BTN,   OUTPUT); digitalWrite(PIN_LED_BTN,   LOW);
  delay(POWER_SETTLE_MS);                                    // let a slow-rising supply settle before anything draws power
  Serial.begin(115200);
  Serial1.begin(31250, SERIAL_8N1, PIN_MIDI_RX, -1);        // MIDI in, RX only
  Serial2.begin(31250, SERIAL_8N1, -1, PIN_RACK_TX);        // rack out, TX only

  pinMode(PIN_CLK, OUTPUT);
  pinMode(PIN_LATCH, OUTPUT);
  pinMode(PIN_DATA_LEFT, INPUT);
  pinMode(PIN_DATA_RIGHT, INPUT);
  digitalWrite(PIN_CLK, LOW);
  digitalWrite(PIN_LATCH, HIGH);
  pinMode(PIN_BTN1, INPUT_PULLUP);
  pinMode(PIN_BTN2, INPUT_PULLUP);

  loadConfig();
  loadNames();
  loadGroupNames();
  loadColors();
  { uint8_t c = prefs.getUChar("fwchan", 255);               // nothing saved yet: a dev build follows the dev channel, a normal build the stable one
    fwChanSel = (c == 255) ? (strstr(FW_VERSION, "-dev.") ? 1 : 0) : (c == 1 ? 1 : 0); }
  ui.nameCh = -1;
  if (!allocWork()) Serial.println("ERROR: not enough memory for the display buffer");

  stripRight.begin();
  stripLeft.begin();
  stripBtn.begin();
  stripRight.clear(); stripLeft.clear(); stripBtn.clear();   // start dark, whatever the data lines did at power-up
  stripShow(stripRight, PIN_LED_RIGHT, 0); stripShow(stripLeft, PIN_LED_LEFT, 1); stripShow(stripBtn, PIN_LED_BTN, 2);
  applyBrightness();
  initLayout();

  uint32_t now = millis();
  for (uint8_t i = 0; i < NUM_SW; i++) lastChg[i] = now - DEBOUNCE_MS;

  allOff();
  sendToRack();                                              // boot state: everything off
  memcpy(viewStr, Str, NUM_CH);

  bootStart();
  Serial.println("Pedalboard v" FW_VERSION " ready. Type ? for commands.");
  Serial.printf("Free memory: %u bytes\n", (unsigned)ESP.getFreeHeap());
  printStatus();
}

// WiFi mode: only WiFi runs. Both buttons = restart into normal operation; hold left = forget the saved network.
void updateModeLoop() {
  static uint32_t holdStart = 0;
  static bool forgot = false;
  updateBtn(btn1);
  updateBtn(btn2);
  pollSerialCommands();                                      // only "k" (virtual buttons) is accepted in this mode
  while (Serial1.available() > 0) Serial1.read();            // MIDI is ignored
  updateTick();
  if (btn1.down && btn2.down) { Serial.println("Leaving WiFi mode: restarting"); delay(100); ESP.restart(); return; }
  if (btn1.down && !btn2.down) {
    if (!holdStart) holdStart = millis();
    if (!forgot && millis() - holdStart >= 1000) { forgot = true; updateForget(); }
  } else { holdStart = 0; forgot = false; }
  renderLeds();
}

// CHECK FOR UPDATES: like WiFi mode the unit stops being a controller until it is done (MIDI is ignored, the rack keeps its state).
void fwModeLoop() {
  updateBtn(btn1);
  updateBtn(btn2);
  pollSerialCommands();                                      // only "k" (virtual buttons) is accepted in this mode
  while (Serial1.available() > 0) Serial1.read();
  fwStep(btn1.down, btn2.down, btn1.pressEv, btn2.pressEv);
  renderLeds();
}

void loop() {
  if (ui.mode == UI_UPDATE) { updateModeLoop(); return; }
  if (ui.mode == UI_FW) { fwModeLoop(); return; }
  updateInput();
  pollMidi();
  pollSerialCommands();
  updateBtn(btn1);
  updateBtn(btn2);

  if (ui.bootStage) {                                        // boot show running: a button press skips it, everything else waits
    if (btn1.pressEv || btn2.pressEv) ui.skipBoot = true;
    renderLeds();
    return;
  }

  // Buttons. A press waits COMBO_MS so that pressing both at once can be told from pressing one.
  // Both together = open the menu from the run screen, or leave it straight away (nothing unsaved is kept).
  static uint32_t pendUntil = 0;
  static uint8_t pendBtn = 0;
  static bool comboLatch = false;
  static bool l1Armed = false;
  static uint32_t l1Start = 0;
  if (!btn1.down && !btn2.down) comboLatch = false;
  if (!comboLatch) {
    if (btn1.down && btn2.down) {
      comboLatch = true;
      pendBtn = 0; l1Armed = false;
      uiGo(ui.mode == UI_RUN ? UI_MENU : UI_RUN, 0);               // both together: open the menu, or leave it
    } else {
      if (btn1.pressEv) {
        if (ui.mode == UI_MENU || ui.mode == UI_GROUPS || ui.mode == UI_SETTINGS) {   // list screens: tap = NEXT (on release), hold = back
          l1Armed = true; l1Start = millis();
        } else { pendBtn = 1; pendUntil = millis() + COMBO_MS; }
      }
      if (l1Armed) {
        if (btn1.down && millis() - l1Start >= HOLD_MS) { l1Armed = false; uiBack(); }
        else if (!btn1.down) { l1Armed = false; uiLeft(); }
      }
      if (btn2.pressEv) { pendBtn = 2; pendUntil = millis() + COMBO_MS; }
      if (pendBtn && (int32_t)(millis() - pendUntil) >= 0) {
        if (pendBtn == 1) uiLeft(); else uiRight();
        pendBtn = 0;
      }
    }
  }

  for (uint8_t i = 0; i < NUM_SW; i++) {
    if (!(pressedEv & MASK(i))) continue;
    if (ui.mode == UI_RUN) {
      midiShow();                                            // a press ends an open MIDI burst (its own toast then wins)
      onSwitchPress(i);
      { uint8_t pc = chOf(i); if (pc < NUM_CH) { ui.nameOn = (Str[pc] == '1'); ui.nameCh = pc; ui.nameSeq = ui.nameSeq + 1; } }
      ui.pressX = 40 + 80 * (int)ledCol[i];                  // where the wave ripple starts
      ui.pressCount = ui.pressCount + 1;                     // the animation jumps
    } else {
      uiSwitch(i);
    }
  }

  if (ui.toast && (int32_t)(millis() - toastUntil) >= 0) { ui.toast = 0; uiBump(); }

  if (pageSaveAt && (int32_t)(millis() - pageSaveAt) >= 0) { pageSaveAt = 0; saveConfig(); }
  uiRunSync();
  renderLeds();
}
