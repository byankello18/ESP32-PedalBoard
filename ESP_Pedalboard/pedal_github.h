// pedal_github.h - firmware updates straight from GitHub (no file to upload).
//
// Two ways in, both using the same code:
//   * Settings -> CHECK FOR UPDATES on the unit: joins the saved WiFi network, asks GitHub for the newest firmware on
//     the chosen channel, shows current -> new, and installs after you hold both buttons for 3 seconds.
//   * The Firmware tab of the WIFI MODE web page: Check for updates / Install.
//
// Channels: STABLE = the newest normal GitHub release (published from the main branch);
//           DEV    = the rolling pre-release tagged "dev" (published from the dev branch).
// Versions are compared as text first, so switching channels can offer the "same" number: 1.1.0-dev.12 -> 1.1.0.
//
// Security: the connection is HTTPS and the server's certificate is checked against the certificate bundle built into
// the ESP32 core (this needs the correct time, so the unit fetches it from an NTP server first). The download is
// also checked for the exact size GitHub announced and, when GitHub provides one, its SHA-256, before the new firmware
// is switched on. If anything is wrong the current firmware simply keeps running.
#include <NetworkClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include <SHA2Builder.h>                        // core's Hash library: same API on core 3.3.x and 4.x (mbedTLS 4 hides sha256.h)

#define GH_REPO          "byankello18/ESP32-PedalBoard"
#define GH_ASSET_PREFIX  "ESP_Pedalboard_"
#define GH_MAX_JSON      32768
#define GH_NET_TIMEOUT   15                    // seconds for the secure handshake and for reads

enum { GH_CH_STABLE = 0, GH_CH_DEV = 1 };

struct GhInfo {
  char     ver[28];                            // e.g. "1.1.0" or "1.1.0-dev.12"
  char     url[300];                           // where the .bin can be downloaded
  uint32_t size;                               // bytes
  char     sha[65];                            // hex SHA-256, "" when GitHub did not give one
};

static uint8_t ghChannel() { return fwChanSel == GH_CH_DEV ? GH_CH_DEV : GH_CH_STABLE; }
static void    ghSetChannel(uint8_t c) { fwChanSel = (c == GH_CH_DEV) ? GH_CH_DEV : GH_CH_STABLE; prefs.putUChar("fwchan", fwChanSel); }
static const char *ghChannelName(uint8_t c) { return c == GH_CH_DEV ? "DEV" : "STABLE"; }

// ---- version comparison
static bool ghParseVer(const char *s, int &a, int &b, int &c, int &dev) {
  a = b = c = 0; dev = -1;
  if (sscanf(s, "%d.%d.%d", &a, &b, &c) != 3) return false;
  const char *d = strstr(s, "-dev.");
  if (d) dev = atoi(d + 5);
  return true;
}

// How does "nw" relate to "cur"? Different text but the same number (dev <-> stable) is a SWITCH.
static uint8_t ghKind(const char *cur, const char *nw) {
  if (!strcmp(cur, nw)) return GK_SAME;
  int a1, b1, c1, d1, a2, b2, c2, d2;
  if (!ghParseVer(cur, a1, b1, c1, d1) || !ghParseVer(nw, a2, b2, c2, d2)) return GK_SWITCH;
  int cmp = (a2 != a1) ? a2 - a1 : (b2 != b1) ? b2 - b1 : c2 - c1;
  if (cmp > 0) return GK_UPDATE;
  if (cmp < 0) return GK_DOWNGRADE;
  if (d1 >= 0 && d2 >= 0) return d2 > d1 ? GK_UPDATE : GK_DOWNGRADE;
  return GK_SWITCH;
}

// ---- the LED task pauses during the install download (see ledTask in the main sketch); ghIdle keeps the LEDs going instead.
extern volatile bool ledHold;
struct GhLedHold { GhLedHold() { ledHold = true; } ~GhLedHold() { ledHold = false; } };

// ---- waiting. The unit's own screens pass a function that keeps the LEDs pulsing, so a slow network doesn't look like a hang.
static void (*ghIdle)() = nullptr;
static void ghWait(uint32_t ms) {
  uint32_t t0 = millis();
  do { if (ghIdle) ghIdle(); delay(10); } while (millis() - t0 < ms);
}

// ---- time (the certificate check needs it) and the secure connection
static bool ghTimeSync(char *err, size_t en) {
  if (time(nullptr) > 1700000000) return true;
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  uint32_t t0 = millis();
  while (time(nullptr) < 1700000000) {
    if (millis() - t0 > 12000) { snprintf(err, en, "COULDN'T GET THE TIME (NTP)"); return false; }
    ghWait(100);
  }
  return true;
}

// Why the last attempt failed, in more detail than the one-line message (shown under it, and sent to the Serial Monitor).
static char ghDetail[64] = "";
static uint16_t ghHeapKb = 0, ghBlockKb = 0;                      // free memory when it failed (a secure connection needs a lot)

static void ghTlsDetail(NetworkClientSecure &cl) {                // the secure layer's own reason, e.g. a certificate problem
  char b[64] = "";
  int c = cl.lastError(b, sizeof(b));
  for (char *q = b; *q; q++) *q = toupper((unsigned char)*q);
  snprintf(ghDetail, sizeof(ghDetail), "%s", b[0] ? b : "NO DETAIL");
  ghHeapKb = ESP.getFreeHeap() / 1024; ghBlockKb = ESP.getMaxAllocHeap() / 1024;
  Serial.printf("GitHub: secure connection failed: %d (%s), free memory %u KB, largest block %u KB\n", c, b, (unsigned)ghHeapKb, (unsigned)ghBlockKb);
}

static bool ghDns(char *err, size_t en) {                         // can this network find GitHub at all?
  IPAddress ip;
  if (WiFi.hostByName("api.github.com", ip)) return true;
  snprintf(err, en, "CAN'T FIND GITHUB (DNS)");
  snprintf(ghDetail, sizeof(ghDetail), "DNS SERVER %s", WiFi.dnsIP().toString().c_str());
  Serial.printf("GitHub: DNS lookup failed (DNS server %s)\n", WiFi.dnsIP().toString().c_str());
  return false;
}

static void ghOpen(NetworkClientSecure &cl, HTTPClient &http, const char *url, bool json) {
  cl.useBuiltinCACertBundle();
  cl.setHandshakeTimeout(GH_NET_TIMEOUT);
  http.setUserAgent("Yankello-Pedalboard/" FW_VERSION);
  http.setConnectTimeout(GH_NET_TIMEOUT * 1000);
  http.setTimeout(GH_NET_TIMEOUT * 1000);
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);        // release files are served from a different host
  http.begin(cl, url);
  if (json) http.addHeader("Accept", "application/vnd.github+json");
}

// Picks the first firmware asset out of GitHub's answer while it is being received (a plain String of the whole answer needs one
// free block of about 4 KB, which a busy heap may not have, and then comes back empty). The values come in this order in the answer:
// asset name, size, digest, download address.
struct GhScan : public Stream {
  size_t total = 0;
  bool   found[4] = {false, false, false, false};
  bool   over = false;                                            // a value was longer than it should be
  // Each value gets just the room its limit in feed() allows (it lives on the loop task's stack while the secure connection,
  // which needs most of that stack, is open: four 304-byte buffers took 1.2 KB, these take 417 bytes).
  char   vName[40], vSize[12], vDigest[65], vUrl[300];
  char  *val[4] = {vName, vSize, vDigest, vUrl};
  int8_t cap = -1;
  size_t capLen = 0;
  uint8_t idx[4] = {0, 0, 0, 0};
  const char *pat[4] = {"\"name\":\"" GH_ASSET_PREFIX, "\"size\":", "\"digest\":\"sha256:", "\"browser_download_url\":\""};
  GhScan() { for (int i = 0; i < 4; i++) val[i][0] = 0; }
  GhScan(const GhScan &) = delete;                                // val points into this object
  GhScan &operator=(const GhScan &) = delete;
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
  size_t write(uint8_t c) override { feed(c); return 1; }
  size_t write(const uint8_t *b, size_t n) override { for (size_t k = 0; k < n; k++) feed(b[k]); return n; }
  void endCap() { val[cap][capLen] = 0; found[cap] = true; cap = -1; }
  void feed(uint8_t c) {
    total++;
    if (cap >= 0) {
      size_t lim = cap == 0 ? sizeof(vName) : (cap == 1 ? sizeof(vSize) : (cap == 2 ? sizeof(vDigest) : sizeof(vUrl)));
      bool stop = (cap == 1) ? !(c >= '0' && c <= '9') : (cap == 2 ? capLen >= 64 : c == '"');
      if (stop) { endCap(); return; }
      if (capLen < lim - 1) val[cap][capLen++] = (char)c; else over = true;
      return;
    }
    for (int p = 0; p < 4; p++) {
      if (found[p] || (p > 0 && !found[0])) continue;
      if (c == (uint8_t)pat[p][idx[p]]) {
        if (!pat[p][++idx[p]]) { idx[p] = 0; cap = p; capLen = 0; return; }
      } else idx[p] = (c == (uint8_t)pat[p][0]) ? 1 : 0;
    }
  }
};

// Open the connection and send the request. A secure connection can drop during the handshake (a reset or a lost packet on the way),
// which looks like "generic error": try once more before giving up.
static int ghGet(NetworkClientSecure &cl, HTTPClient &http, const char *url, bool json) {
  ghOpen(cl, http, url, json);
  int code = http.GET();
  if (code < 0) {
    ghTlsDetail(cl);                                              // keep the reason (and a line in the Serial Monitor) from the first try
    http.end();
    cl.stop();
    ghWait(1500);
    ghOpen(cl, http, url, json);
    code = http.GET();
    Serial.printf("GitHub: second try: %d\n", code);
  }
  return code;
}

// Read an answer of known length into 'dst' through a small buffer on the stack. HTTPClient's writeToStream() first asks for one
// free block the size of the answer (up to 4 KB); with the secure connection open that block is sometimes not there, and it then
// returns -8 (too little RAM) without reading a byte. Seen on the spare board: "0 bytes, size announced 3771, read result -8".
// Returns the bytes read, or a negative HTTPClient error.
static int ghReadBody(HTTPClient &http, int sz, Stream &dst) {
  if (sz <= 0) return http.writeToStream(&dst);                   // no length announced (chunked): HTTPClient decodes it
  NetworkClient *st = http.getStreamPtr();
  if (!st) return -4;                                             // HTTPC_ERROR_NOT_CONNECTED
  uint8_t b[256];
  int got = 0;
  uint32_t last = millis();
  while (got < sz) {
    int a = st->available();
    if (a <= 0) {
      if (!st->connected()) return got ? got : -5;                // HTTPC_ERROR_CONNECTION_LOST
      if (millis() - last > (uint32_t)GH_NET_TIMEOUT * 1000) return got ? got : -11;   // HTTPC_ERROR_READ_TIMEOUT
      if (ghIdle) ghIdle();
      delay(2);
      continue;
    }
    size_t want = (size_t)a < sizeof(b) ? (size_t)a : sizeof(b);
    if (want > (size_t)(sz - got)) want = (size_t)(sz - got);
    int r = (int)st->readBytes(b, want);
    if (r <= 0) continue;
    dst.write(b, (size_t)r);
    got += r;
    last = millis();
  }
  return got;
}

// ---- ask GitHub for the newest firmware on a channel
static bool ghFetchOnce(uint8_t ch, GhInfo &out, char *err, size_t en) {
  memset(&out, 0, sizeof(out));
  ghDetail[0] = 0; ghHeapKb = ghBlockKb = 0;
  if (WiFi.status() != WL_CONNECTED) { snprintf(err, en, "NOT CONNECTED TO WIFI"); return false; }
  if (!ghTimeSync(err, en)) return false;
  if (!ghDns(err, en)) return false;
  char url[120];
  snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases/%s", GH_REPO, ch == GH_CH_DEV ? "tags/dev" : "latest");
  NetworkClientSecure cl;
  HTTPClient http;
  int code = ghGet(cl, http, url, true);
  if (code == 404) { http.end(); snprintf(err, en, ch == GH_CH_DEV ? "NO DEV BUILD PUBLISHED YET" : "NO RELEASE PUBLISHED YET"); return false; }
  if (code != 200) {
    if (code < 0) { ghTlsDetail(cl); snprintf(err, en, "SECURE CONNECTION FAILED (%d)", code); }
    else          snprintf(err, en, "GITHUB ANSWERED %d", code);
    http.end();
    return false;
  }
  int sz = http.getSize();
  if (sz > GH_MAX_JSON) { http.end(); snprintf(err, en, "ANSWER FROM GITHUB TOO LARGE"); return false; }
  GhScan sc;                                                      // read as it arrives: no block of memory the size of the answer is needed
  int wr = ghReadBody(http, sz, sc);                              // bytes, or a negative HTTPClient error (e.g. -5 connection lost)
  http.end();
  int gotLen = (int)sc.total;

  if (!sc.found[0]) {
    snprintf(err, en, "NO FIRMWARE FILE IN THAT RELEASE");
    snprintf(ghDetail, sizeof(ghDetail), "GOT %d OF %d BYTES", gotLen, sz);       // a short answer means it was cut off on the way
    Serial.printf("GitHub: no firmware file in the answer (%d bytes, size announced %d, read result %d), free memory %u KB, largest block %u KB\n", gotLen, sz, wr,
                  (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMaxAllocHeap() / 1024));
    return false;
  }
  if (!sc.found[3]) { snprintf(err, en, "UNEXPECTED ANSWER FROM GITHUB"); return false; }
  size_t nl = strlen(sc.val[0]);
  if (nl < 5 || strcmp(sc.val[0] + nl - 4, ".bin") != 0) { snprintf(err, en, "NO FIRMWARE FILE IN THAT RELEASE"); return false; }
  sc.val[0][nl - 4] = 0;                                          // "<version>.bin" -> "<version>"
  if (!sc.val[0][0] || strlen(sc.val[0]) >= sizeof(out.ver) || sc.over || strlen(sc.val[3]) >= sizeof(out.url) || strncmp(sc.val[3], "https://", 8) != 0) {
    snprintf(err, en, "UNEXPECTED ANSWER FROM GITHUB"); return false;
  }
  strcpy(out.ver, sc.val[0]);
  strcpy(out.url, sc.val[3]);
  if (sc.found[1]) out.size = (uint32_t)strtoul(sc.val[1], nullptr, 10);
  if (sc.found[2] && strlen(sc.val[2]) == 64) strcpy(out.sha, sc.val[2]);
  if (out.size < 100000 || out.size > 1900000) { snprintf(err, en, "UNEXPECTED FILE SIZE FROM GITHUB"); return false; }
  return true;
}

// No GhLedHold here: the only caller with the LED task running is the web page's check (WiFi mode), and there the task
// keeps the LEDs breathing through the secure connection's handshake, which blocks the loop for 2-3 s (ghIdle can't run
// inside it). The hold was for the LED library re-creating its RMT channel on every send; stripShow() keeps one per strip.
static bool ghFetch(uint8_t ch, GhInfo &out, char *err, size_t en) {   // one retry if the answer came back without the file (cut off, or not up to date yet)
  if (ghFetchOnce(ch, out, err, en)) return true;
  if (strncmp(err, "NO FIRMWARE FILE", 16) != 0 && strncmp(err, "UNEXPECTED ANSWER", 17) != 0) return false;
  ghWait(2000);
  return ghFetchOnce(ch, out, err, en);
}

// ---- download and install. 'tick' is called often (keeps the screen / web page alive); 'prog' gets bytes so far.
static bool ghInstall(const GhInfo &gi, void (*tick)(), void (*prog)(uint32_t done, uint32_t total), char *err, size_t en) {
  GhLedHold hold;
  ghDetail[0] = 0;
  if (WiFi.status() != WL_CONNECTED) { snprintf(err, en, "NOT CONNECTED TO WIFI"); return false; }
  if (!ghTimeSync(err, en)) return false;
  // Reserve the update's own memory first: once the secure connection is open (it holds about 40 KB) there may be no free block left for it.
  Update.abort();                                                 // clears anything left over from an earlier attempt
  if (!Update.begin(gi.size)) {
    char b[48]; snprintf(b, sizeof(b), "%s", Update.errorString());
    for (char *q = b; *q; q++) *q = toupper((unsigned char)*q);
    ghHeapKb = ESP.getFreeHeap() / 1024; ghBlockKb = ESP.getMaxAllocHeap() / 1024;
    snprintf(ghDetail, sizeof(ghDetail), "%s", b);
    Serial.printf("GitHub: Update.begin(%u) failed: %s, free memory %u KB, largest block %u KB\n", (unsigned)gi.size, b, (unsigned)ghHeapKb, (unsigned)ghBlockKb);
    snprintf(err, en, "COULDN'T START THE UPDATE");
    return false;
  }
  uint8_t *buf = (uint8_t *)malloc(2048);
  if (!buf) { Update.abort(); snprintf(err, en, "OUT OF MEMORY"); return false; }
  NetworkClientSecure cl;
  HTTPClient http;
  int code = ghGet(cl, http, gi.url, false);
  if (code != 200) {
    if (code < 0) { ghTlsDetail(cl); snprintf(err, en, "SECURE CONNECTION FAILED (%d)", code); }
    else          snprintf(err, en, "DOWNLOAD REFUSED (%d)", code);
    Update.abort(); free(buf); http.end();
    return false;
  }
  int len = http.getSize();
  if (len > 0 && (uint32_t)len != gi.size) { Update.abort(); free(buf); http.end(); snprintf(err, en, "FILE SIZE DOES NOT MATCH THE RELEASE"); return false; }
  SHA256Builder sha;
  sha.begin();

  NetworkClient *st = http.getStreamPtr();
  uint32_t done = 0, lastData = millis();
  bool ok = true;
  const char *why = "";
  while (done < gi.size) {
    if (tick) tick();
    int avail = st->available();
    if (avail <= 0) {
      if (!st->connected()) { ok = false; why = "CONNECTION LOST DURING DOWNLOAD"; break; }
      if (millis() - lastData > (uint32_t)GH_NET_TIMEOUT * 1000) { ok = false; why = "DOWNLOAD STALLED"; break; }
      delay(2);
      continue;
    }
    size_t want = (size_t)avail < 2048 ? (size_t)avail : 2048;
    if (want > gi.size - done) want = gi.size - done;
    int r = st->readBytes(buf, want);
    if (r <= 0) continue;
    lastData = millis();
    if (Update.write(buf, r) != (size_t)r) { ok = false; why = "WRITE FAILED"; break; }
    sha.add(buf, r);
    done += r;
    if (prog) prog(done, gi.size);
  }
  uint8_t dig[32];
  sha.calculate();
  sha.getBytes(dig);
  free(buf);
  http.end();

  if (ok && done != gi.size) { ok = false; why = "DOWNLOAD INCOMPLETE"; }
  if (ok && gi.sha[0]) {                                          // checksum, when GitHub gave one: compared before the new firmware is switched on
    char hex[65];
    for (int i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", dig[i]);
    if (strcasecmp(hex, gi.sha) != 0) { ok = false; why = "CHECKSUM DOES NOT MATCH"; }
  }
  if (!ok) { Update.abort(); snprintf(err, en, "%s", why); return false; }
  if (!Update.end(true)) { snprintf(err, en, "NOT A VALID FIRMWARE FILE"); return false; }
  return true;
}

// ================================================================ on the unit: Settings -> CHECK FOR UPDATES
#define FW_JOIN_TIMEOUT 20000

static GhInfo   fwInfo;
static uint32_t fwJoinStart = 0, fwRestartAt = 0, fwHoldStart = 0, fwSingleStart = 0, fwLastBump = 0;
static bool     fwArmed = false;
static char     fwAutoVer[28] = "";                              // set when the web page asked for an install: that version goes in without the confirm screen
static uint8_t  fwBtnPrev = 0;

void setBtns(const char *l0, uint8_t c0, bool e0, const char *l1, uint8_t c1, bool e1);   // main sketch

static const char *fwKindWord(uint8_t k) { return k == GK_UPDATE ? "UPDATE" : (k == GK_DOWNGRADE ? "DOWNGRADE" : "SWITCH"); }

void fwLabels() {
  switch (fwUi.state) {
    case FW_JOIN:    setBtns("CANCEL", BC_RED, true, nullptr, BC_NONE, false); break;
    case FW_SAME:
    case FW_ERR:     setBtns("BACK", BC_BLUE, true, nullptr, BC_NONE, false); break;
    case FW_AVAIL:   setBtns("CANCEL", BC_RED, true, fwKindWord(fwUi.kind), BC_GREEN, true); break;
    case FW_CONFIRM: setBtns("HOLD", BC_GREEN, true, "HOLD", BC_GREEN, true); break;
    default:         setBtns(nullptr, BC_NONE, false, nullptr, BC_NONE, false); break;   // working: no buttons
  }
}

static void fwSet(uint8_t st) { fwUi.state = st; fwLabels(); ui.version = ui.version + 1; }
static void fwFail(const char *m) {
  strncpy(fwUi.msg, m, sizeof(fwUi.msg) - 1); fwUi.msg[sizeof(fwUi.msg) - 1] = 0;
  strncpy(fwUi.detail, ghDetail, sizeof(fwUi.detail) - 1); fwUi.detail[sizeof(fwUi.detail) - 1] = 0;
  fwUi.heapKb = ghHeapKb; fwUi.blockKb = ghBlockKb;
  ghDetail[0] = 0;
  WiFi.disconnect(true);
  fwSet(FW_ERR);
}

static void fwBegin() {
  memset(&fwUi, 0, sizeof(fwUi));
  ghDetail[0] = 0;
  fwUi.chan = ghChannel();
  strncpy(fwUi.cur, FW_VERSION, sizeof(fwUi.cur) - 1);
  fwHoldStart = fwSingleStart = 0; fwArmed = false; fwRestartAt = 0;
  static bool evt = false;
  if (!evt) { evt = true; WiFi.onEvent(upWifiEvent, ARDUINO_EVENT_WIFI_STA_DISCONNECTED); }
  char ss[34] = "", pw[66] = "";
  prefs.getString("wssid", ss, sizeof(ss));
  prefs.getString("wpass", pw, sizeof(pw));
  if (!ss[0]) { fwFail("NO WIFI SAVED - SET IT UP IN WIFI MODE"); return; }
  strncpy(fwUi.ssid, ss, sizeof(fwUi.ssid) - 1);
  WiFi.mode(WIFI_OFF);
  delay(100);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);                                           // same as WiFi mode: radio power saving wakes the radio ~10x a second, and that makes the screen flicker
  WiFi.setHostname("pedalboard");
  upReason = 0; upShown = 0;
  WiFi.begin(ss, pw);
  fwJoinStart = millis();
  fwSet(FW_JOIN);
}

static void fwExit() {                                            // back to the Settings menu, WiFi off
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  uiGo(UI_SETTINGS, 9);
}

static void fwProgress(uint32_t done, uint32_t total) {
  fwUi.kb = done / 1024; fwUi.totalKb = (total + 1023) / 1024;
  if (millis() - fwLastBump > 250) { fwLastBump = millis(); ui.version = ui.version + 1; }
}

void renderLeds();                                                // main sketch: keeps the LED breathing during the download
static void fwKeepAlive() { renderLeds(); }

// The slow steps: join, check, download. Each one blocks, the display task keeps drawing.
static void fwWork() {
  ghIdle = fwKeepAlive;
  if (fwUi.state == FW_JOIN) {
    if (WiFi.status() == WL_CONNECTED) {
      fwSet(FW_CHECK);
      char err[48] = "";
      if (!ghFetch(fwUi.chan, fwInfo, err, sizeof(err))) { fwFail(err); return; }
      strncpy(fwUi.nw, fwInfo.ver, sizeof(fwUi.nw) - 1);
      fwUi.kind = ghKind(fwUi.cur, fwInfo.ver);
      Serial.printf("GitHub %s: running %s, newest %s (kind %d)\n", ghChannelName(fwUi.chan), fwUi.cur, fwInfo.ver, fwUi.kind);
      if (fwAutoVer[0] && fwUi.kind != GK_SAME && !strcmp(fwAutoVer, fwInfo.ver)) { fwAutoVer[0] = 0; fwUi.kb = 0; fwSet(FW_DOWNLOAD); }
      else { fwAutoVer[0] = 0; fwSet(fwUi.kind == GK_SAME ? FW_SAME : FW_AVAIL); }
    } else if (millis() - fwJoinStart > FW_JOIN_TIMEOUT) {
      const char *t = upReasonText(upReason);
      char m[48];
      snprintf(m, sizeof(m), "COULDN'T JOIN%s%s", t[0] ? " - " : "", t);
      fwFail(m);
    } else if (upReason != upShown) {
      upShown = upReason;
      const char *t = upReasonText(upShown);
      if (t[0]) { strncpy(fwUi.msg, t, sizeof(fwUi.msg) - 1); ui.version = ui.version + 1; }
    }
  } else if (fwUi.state == FW_DOWNLOAD) {
    char err[48] = "";
    fwUi.kb = 0; fwUi.totalKb = (fwInfo.size + 1023) / 1024;
    if (ghInstall(fwInfo, fwKeepAlive, fwProgress, err, sizeof(err))) {
      fwRestartAt = millis() + 1800;
      fwSet(FW_DONE);
    } else {
      char m[48];
      snprintf(m, sizeof(m), "%s", err);
      fwFail(m);
    }
  }
}

// Called from loop() while the unit is in this mode. a = left button down, b = right button down, pa/pb = press events.
static void fwStep(bool a, bool b, bool pa, bool pb) {
  uint32_t now = millis();
  if (fwRestartAt && (int32_t)(now - fwRestartAt) >= 0) ESP.restart();
  switch (fwUi.state) {
    case FW_JOIN:
      if (pa) { fwExit(); return; }
      fwWork();
      break;
    case FW_SAME:
    case FW_ERR:
      if (pa || pb) fwExit();
      break;
    case FW_AVAIL:
      if (pa) fwExit();
      else if (pb) { fwArmed = false; fwHoldStart = fwSingleStart = 0; fwUi.hold = 0; fwSet(FW_CONFIRM); }
      break;
    case FW_CONFIRM: {
      if (!fwArmed) { if (!a && !b) fwArmed = true; break; }       // wait until the press that got us here is released
      if (a && b) {
        fwSingleStart = 0;
        if (!fwHoldStart) fwHoldStart = now;
        uint32_t held = now - fwHoldStart;
        uint8_t pct = held >= 3000 ? 100 : (uint8_t)(held / 30);
        if (pct != fwUi.hold) { fwUi.hold = pct; ui.version = ui.version + 1; }
        if (held >= 3000) { fwSet(FW_DOWNLOAD); }
      } else if (fwHoldStart) {                                    // one was let go before 3 seconds: cancelled
        fwExit();
      } else if (a || b) {                                         // a single button on its own cancels (after a moment, so two can arrive together)
        if (!fwSingleStart) fwSingleStart = now;
        else if (now - fwSingleStart > 400) fwExit();
      } else fwSingleStart = 0;
      break;
    }
    case FW_DOWNLOAD:
      fwWork();
      break;
    default: break;
  }
}

// ================================================================ on the web page (WIFI MODE)
static GhInfo  ghWebInfo;

// The secure connection needs most of the memory that is left while the web server runs. mDNS (pedalboard.local) is paused
// for the check: it frees its memory, and an mDNS packet arriving at the worst moment crashed the unit on the spare board
// (out of memory inside mDNS). It is started again right after.
struct GhMdnsPause {
  bool on;
  GhMdnsPause() : on(upMdnsOn) {
    uint32_t f0 = ESP.getFreeHeap(), b0 = ESP.getMaxAllocHeap();
    if (on) MDNS.end();
    Serial.printf("GitHub check: free memory %u KB, largest block %u KB (mDNS paused: %u KB, %u KB)\n", (unsigned)(f0 / 1024), (unsigned)(b0 / 1024),
                  (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMaxAllocHeap() / 1024));
  }
  ~GhMdnsPause() { if (on) MDNS.begin("pedalboard"); }
};

static void ghWebCheck() {                                        // GET /api/fwcheck
  GhMdnsPause mdnsPause;
  ghIdle = fwKeepAlive;                                           // keeps the LEDs pulsing while it waits
  char err[48] = "";
  String o;
  ghDetail[0] = 0;
  if (upApMode || WiFi.status() != WL_CONNECTED) {
    snprintf(err, sizeof(err), "JOIN YOUR HOME NETWORK FIRST (NETWORK TAB)");
  } else {
    uint8_t ch = ghChannel();
    if (ghFetch(ch, ghWebInfo, err, sizeof(err))) {
      uint8_t k = ghKind(FW_VERSION, ghWebInfo.ver);
      char tmp[160];
      snprintf(tmp, sizeof(tmp), "{\"ok\":1,\"ch\":%d,\"cur\":\"%s\",\"nw\":\"%s\",\"kind\":%d,\"kb\":%lu}", ch, FW_VERSION, ghWebInfo.ver, k, (unsigned long)((ghWebInfo.size + 1023) / 1024));
      upServer.send(200, "application/json", tmp);
      return;
    }
  }
  o = "{\"ok\":0,\"err\":\"";
  for (const char *p = err; *p; p++) { if (*p == '"' || *p == '\\') o += '\\'; o += *p; }
  if (ghDetail[0]) { o += " - "; for (const char *p = ghDetail; *p; p++) { if (*p == '"' || *p == '\\') o += '\\'; o += *p; } }
  if (ghHeapKb) { char m[48]; snprintf(m, sizeof(m), " (FREE MEMORY %u KB, LARGEST BLOCK %u KB)", (unsigned)ghHeapKb, (unsigned)ghBlockKb); o += m; }
  o += "\"}";
  upServer.send(200, "application/json", o);
}

// Installing from the web page: with the web server running and the browser connected there is not enough memory left for the secure
// download, so the unit restarts and does it on its own screen (the same path as CHECK FOR UPDATES), skipping the confirm screen.
static void ghWebInstall() {                                      // POST /api/fwinstall (installs what the last check found)
  if (!ghWebInfo.url[0]) { upServer.send(400, "text/plain", "Check for updates first."); return; }
  prefs.putString("fwauto", ghWebInfo.ver);                       // the version the page showed: only that one is installed without asking
  upServer.send(200, "text/plain", "OK");
  upRestartAt = millis() + 1200;
}

static void ghWebChannel() {                                      // POST /api/fwchan
  ghSetChannel(upServer.arg("c").toInt() == 1 ? GH_CH_DEV : GH_CH_STABLE);
  ghWebInfo.url[0] = 0;                                           // the last check was for the other channel
  upServer.send(200, "text/plain", "OK");
}

// At power-up: did the web page ask for an install? Takes the request (once only) and remembers the version.
bool fwAutoTake() {
  char v[28] = "";
  prefs.getString("fwauto", v, sizeof(v));
  if (!v[0]) return false;
  prefs.remove("fwauto");                                         // once only: a failed attempt must not repeat on every restart
  strncpy(fwAutoVer, v, sizeof(fwAutoVer) - 1);
  return true;
}

// The web page asked for an install, so go straight to the update screens and install it.
void fwAutoBoot() {
  if (!fwAutoTake()) return;
  uiGo(UI_FW, 0);
  fwBegin();
}
