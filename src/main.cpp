// esp32-wifi-lab — v1: beacon farm + management console
//
// v0's raw-beacon injection (esp_wifi_80211_tx, per-SSID BSSIDs, 1 Mbps basic
// rate) now driven by a phone-friendly web console served from the board's own
// softAP (join "wifi-lab-console", open 192.168.4.1):
//
//   - fleet generation: prefix+number / prefix+random-tail / random word-like
//   - live count control (1..200), regenerate batch
//   - daily schedule with per-day re-rolled ±jitter
//   - clock synced from the management browser (Date.now) — no NTP needed
//   - live view of every active SSID
//
// AP+raw-tx share one channel (single radio): management AP, console traffic
// and the fake-beacon farm all live on CHANNEL. Classic ESP32 is 2.4GHz-only
// (radio hardware; 5G needs an ESP32-C6 as a second board).

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <time.h>
#include <LittleFS.h>
#include "esp_wifi.h"
#include "page.h"

static const char* AP_SSID  = "wifi-lab-console";
static const char* AP_PASS  = "wifilab1234";     // documented; console-only network
static const uint8_t CHANNEL = 6;
static const int    MAX_FLEET = 200;
static const int    MAX_SSID  = 96;    // raw beacons allow up to 255 bytes;
                                                // 96 = 32 汉字 — far beyond the 32-byte config-API limit
static const char* FW_VER   = "v1.0.0";

// ---- state ----
Preferences prefs;
WebServer web(80);
static char fleet[MAX_FLEET][MAX_SSID + 1];
static uint8_t fleetCount = 0;                 // generated batch
static uint8_t wantCount = 32;                 // requested count
static uint8_t fleetMode = 1;                  // 0=prefix+num 1=random 2=prefix+rand-tail
static char fleetPrefix[25] = "wifi-lab";   // bytes; UTF-8 (中文) passes through
static bool power = true;                      // beacon tx gate
static bool schedEn = false;
static int16_t onMin = 8 * 60, offMin = 23 * 60;
static uint8_t jitMin = 0;
static uint32_t beacons = 0;
static uint8_t BASE_MAC[6];
static time_t clockEpoch = 0; static uint32_t clockSyncMs = 0;
static uint32_t curDay = 0; static int16_t onJit = 0, offJit = 0;

static time_t nowT() { return clockEpoch ? clockEpoch + (millis() - clockSyncMs) / 1000 : 0; }
static bool synced() { return clockEpoch != 0; }
static int16_t rollJit() { return jitMin ? (int16_t)(esp_random() % (2 * jitMin + 1)) - jitMin : 0; }


// fleet persisted in LittleFS (19KB blob doesn't fit the NVS partition)
static void saveFleetFile() {
  File f = LittleFS.open("/fleet.txt", "w");
  if (!f) return;
  for (int i = 0; i < fleetCount; i++) f.println(fleet[i]);
  f.close();
}
static bool loadFleetFile() {
  File f = LittleFS.open("/fleet.txt", "r");
  if (!f) return false;
  int n = 0;
  while (f.available() && n < MAX_FLEET) {
    String l = f.readStringUntil('\n'); l.trim();
    if (l.length() && l.length() <= MAX_SSID) strlcpy(fleet[n++], l.c_str(), MAX_SSID + 1);
  }
  f.close();
  fleetCount = n;
  return n > 0;
}

// ---------- fleet generation ----------
static const char* CONS = "bcdfghjklmnpqrstvwxz";
static const char* VOW  = "aeiouy";
static const char* ALNUM = "abcdefghijklmnopqrstuvwxyz0123456789";

static void randomWord(char* out, size_t cap) {
  // word-like: 2-3 syllables + optional digit pair — looks organic, not serial
  int syl = 2 + (esp_random() % 2);
  size_t n = 0;
  for (int s = 0; s < syl && n + 3 < cap; s++) {
    out[n++] = CONS[esp_random() % 20];
    out[n++] = VOW[esp_random() % 6];
    if (s == 0 && (esp_random() % 3) == 0) out[0] -= 32;   // sometimes Capitalized
  }
  if (esp_random() % 3 == 0 && n + 3 < cap) {              // sometimes a number
    out[n++] = '-';
    out[n++] = '1' + esp_random() % 9;
    if (esp_random() % 2) out[n++] = '0' + esp_random() % 10;
  }
  out[n] = 0;
}


// random Chinese-looking names: 2-6 汉字 + household-style suffix
static const char* CJK[] = {"小","明","华","强","伟","国","家","星","光","天","地","金","银",
  "山","海","江","河","云","风","花","春","夏","秋","东","南","西","北","快","乐","福",
  "网","络","联","通","移","动","电","信","宽","带","线","号","加","速","宇","航","青",
  "蓝","紫","猫","狗","茶","书","梦","想","飞","跃"};
static const char* CSUF[] = {"", "WiFi", "网络", "5G", "宽带", "专线", "之家", "的网"};
#define NCJK (sizeof(CJK)/sizeof(CJK[0]))
#define NCSUF (sizeof(CSUF)/sizeof(CSUF[0]))
static void randomCjk(char* out, size_t cap) {
  size_t n = 0;
  int words = 2 + (int)(esp_random() % 5);              // 2..6 汉字, 混长短更像真
  for (int w = 0; w < words && n + 4 < cap; w++) {
    const char* c = CJK[esp_random() % NCJK];
    size_t l = strlen(c);
    memcpy(out + n, c, l); n += l;
  }
  const char* suf = CSUF[esp_random() % NCSUF];
  if (*suf && n + strlen(suf) + 1 < cap) { out[n++] = ' '; memcpy(out + n, suf, strlen(suf)); n += strlen(suf); }
  out[n] = 0;
}

static void sanitizePrefix(char* p) {
  // SSIDs are byte strings — UTF-8 (e.g. Chinese) is legal and phones render it.
  // Keep printable bytes, cap at 24, cut on a UTF-8 character boundary, trim spaces.
  size_t n = 0;
  for (char* c = p; *c && n < 88; c++) {
    const uint8_t b = (uint8_t)*c;
    if (b >= 0x20 && b != 0x7F) p[n++] = *c;
  }
  p[n] = 0;
  if (n > 0 && ((uint8_t)p[n-1] & 0xC0) == 0x80) {   // cut mid-UTF8-char → drop it
    while (n > 0 && ((uint8_t)p[n-1] & 0xC0) == 0x80) n--;
    if (n > 0) n--;
    p[n] = 0;
  }
  while (n > 0 && p[n-1] == ' ') p[--n] = 0;
}

static void genFleet() {
  fleetCount = wantCount < MAX_FLEET ? wantCount : MAX_FLEET;
  char sep[2] = {'-', 0};
  size_t pl = strlen(fleetPrefix);
  if (pl && (fleetPrefix[pl-1] == '-' || fleetPrefix[pl-1] == '_')) sep[0] = 0;
  for (int i = 0; i < fleetCount; i++) {
    if (fleetMode == 0) snprintf(fleet[i], 33, "%s%s%03d", fleetPrefix, sep, i + 1);
    else if (fleetMode == 2) {
      char tail[5];
      for (int k = 0; k < 4; k++) tail[k] = ALNUM[esp_random() % 36];
      tail[4] = 0;
      snprintf(fleet[i], 33, "%s%s%s", fleetPrefix, sep, tail);
    } else if (fleetMode == 3) randomCjk(fleet[i], MAX_SSID + 1);
    else randomWord(fleet[i], 33);
  }
  saveFleetFile();
}

// ---------- raw beacon injection (v0 core) ----------
static void sendBeacon(const char* ssid, uint8_t idx) {
  uint8_t bssid[6];
  memcpy(bssid, BASE_MAC, 6);
  bssid[5] ^= idx;
  static const uint8_t BC[6] = {0xff,0xff,0xff,0xff,0xff,0xff};
  static const uint8_t RATES[] = {0x01, 0x08, 0x82,0x84,0x8b,0x96, 0x0c,0x12,0x18,0x24};
  uint8_t f[160]; int i = 0;   // header+tags + up to 96B SSID
  f[i++] = 0x80; f[i++] = 0x00; f[i++] = 0x00; f[i++] = 0x00;      // beacon frame
  memcpy(f + i, BC, 6);    i += 6;
  memcpy(f + i, bssid, 6); i += 6;
  memcpy(f + i, bssid, 6); i += 6;
  f[i++] = 0x00; f[i++] = 0x00;
  memset(f + i, 0, 8); i += 8;                                      // timestamp
  f[i++] = 0x64; f[i++] = 0x00;                                     // 100 TU
  f[i++] = 0x31; f[i++] = 0x00;                                     // ESS
  const uint8_t sl = (uint8_t)strlen(ssid);
  f[i++] = 0x00; f[i++] = sl; memcpy(f + i, ssid, sl); i += sl;     // SSID
  memcpy(f + i, RATES, sizeof(RATES)); i += sizeof(RATES);
  f[i++] = 0x03; f[i++] = 0x01; f[i++] = CHANNEL;
  esp_wifi_80211_tx(WIFI_IF_STA, f, i, false);
}

// ---------- probe responder ----------
// Phones discover networks by ACTIVE scanning: they broadcast probe requests
// and list whoever answers. Beacon-only farms rely on lucky timing (each SSID
// beacons ~6/s vs a real AP's 10/s AND answers probes instantly) — through a
// wall the catch probability collapses. Here we parse probe requests in the
// promiscuous RX callback and answer with probe RESPONSES for our fleet, so
// fake networks behave like real ones in every scan list.
static uint8_t probeFrom[6];          // latest requester MAC
static volatile uint32_t probeAt = 0; // timestamp of latest probe
static volatile bool probeValid = false;
static uint32_t respOff = 0;          // rotating window into the fleet

static void promiscCb(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_MGMT) return;
  const uint8_t* p = (const uint8_t*)((wifi_promiscuous_pkt_t*)buf)->payload;
  const uint16_t fc = p[0] | (p[1] << 8);
  if (((fc >> 4) & 0xF) != 4) return;                 // probe request only
  const uint8_t* dst = p + 4;                         // addr1
  const uint8_t* src = p + 10;                        // addr2 (requester)
  static const uint8_t BC[6] = {0xff,0xff,0xff,0xff,0xff,0xff};
  bool forUs = !memcmp(dst, BC, 6);
  if (!forUs) {                                        // directed at one of our BSSIDs?
    uint8_t b[6]; memcpy(b, BASE_MAC, 6);
    for (int i = 0; i < fleetCount && !forUs; i++) { b[5] = BASE_MAC[5] ^ i; if (!memcmp(dst, b, 6)) forUs = true; }
  }
  if (forUs) { memcpy(probeFrom, src, 6); probeAt = millis(); probeValid = true; }
}

#define RESP_PER_PROBE 16          // frames per burst; repeated over the dwell window
static void answerProbes() {
  if (!probeValid) return;
  // keep answering for 500ms after each probe (scanner channel-dwell window):
  // drivers drop oversized single bursts, so repeat smaller batches instead
  if (millis() - probeAt > 500) { probeValid = false; return; }
  static uint32_t lastBurst = 0;
  if (millis() - lastBurst < 120) return;
  lastBurst = millis();
  // probe responses at 6 Mbps (a real-AP convention; all clients support it)
  // — 6x faster airtime than the 1M beacon rate, more frames per dwell window
  esp_wifi_config_80211_tx_rate(WIFI_IF_STA, WIFI_PHY_RATE_6M);

  static const uint8_t RATES[] = {0x01, 0x08, 0x82,0x84,0x8b,0x96, 0x0c,0x12,0x18,0x24};
  for (int k = 0; k < RESP_PER_PROBE && fleetCount; k++) {
    const int i = (respOff + k) % fleetCount;
    uint8_t bssid[6]; memcpy(bssid, BASE_MAC, 6); bssid[5] ^= i;
    uint8_t f[160]; int n = 0;
    f[n++] = 0x50; f[n++] = 0x00;                    // FC: probe response
    f[n++] = 0x00; f[n++] = 0x00;
    memcpy(f + n, probeFrom, 6); n += 6;             // addr1: the requester
    memcpy(f + n, bssid, 6);    n += 6;              // addr2/3: our BSSID
    memcpy(f + n, bssid, 6);    n += 6;
    f[n++] = 0x00; f[n++] = 0x00;
    memset(f + n, 0, 8); n += 8;                     // timestamp
    f[n++] = 0x64; f[n++] = 0x00;                    // interval 100 TU
    f[n++] = 0x31; f[n++] = 0x00;                    // capability: ESS
    const uint8_t sl = (uint8_t)strlen(fleet[i]);
    f[n++] = 0x00; f[n++] = sl; memcpy(f + n, fleet[i], sl); n += sl;
    memcpy(f + n, RATES, sizeof(RATES)); n += sizeof(RATES);
    f[n++] = 0x03; f[n++] = 0x01; f[n++] = CHANNEL;
    esp_wifi_80211_tx(WIFI_IF_STA, f, n, false);
  }
  respOff = (respOff + RESP_PER_PROBE) % (fleetCount ? fleetCount : 1);
  esp_wifi_config_80211_tx_rate(WIFI_IF_STA, WIFI_PHY_RATE_1M_L);   // beacons back to basic rate
}

// ---------- schedule ----------
static void rollDaily(time_t t) {            // per-day jitter re-roll (shared: schedule + UI)
  uint32_t day = (uint32_t)(t / 86400);
  if (day != curDay) { curDay = day; onJit = rollJit(); offJit = rollJit(); }
}
static void scheduleTick() {
  if (!schedEn || !synced()) return;
  time_t t = nowT();
  rollDaily(t);
  struct tm tmv; localtime_r(&t, &tmv);
  const int m = tmv.tm_hour * 60 + tmv.tm_min;
  const int a = onMin + onJit, b = offMin + offJit;
  const bool want = (a <= b) ? (m >= a && m < b) : (m >= a || m < b);   // overnight ok
  if (want != power) { power = want; prefs.putBool("power", power); }
}

// ---------- web api ----------
static void jsonState() {
  char m[18]; snprintf(m, sizeof(m), "%02x:%02x:%02x:%02x:%02x:%02x",
                       BASE_MAC[0],BASE_MAC[1],BASE_MAC[2],BASE_MAC[3],BASE_MAC[4],BASE_MAC[5]);
  time_t t = nowT(); struct tm tmv; localtime_r(&t, &tmv);
  char clk[8] = "--:--"; if (synced()) strftime(clk, sizeof(clk), "%H:%M", &tmv);
  char effOnS[8] = "-", effOffS[8] = "-";   // today's window with jitter applied
  if (schedEn && synced()) {
    rollDaily(t);
    int a = ((onMin + onJit) % 1440 + 1440) % 1440, b = ((offMin + offJit) % 1440 + 1440) % 1440;
    snprintf(effOnS, sizeof(effOnS), "%02d:%02d", a / 60, a % 60);
    snprintf(effOffS, sizeof(effOffS), "%02d:%02d", b / 60, b % 60);
  }
  char onS[6], offS[6];
  snprintf(onS, sizeof(onS), "%02d:%02d", onMin / 60, onMin % 60);
  snprintf(offS, sizeof(offS), "%02d:%02d", offMin / 60, offMin % 60);
  uint32_t up = millis() / 1000;
  String j = String("{\"fw\":\"") + FW_VER + "\",\"power\":" + (power ? "true" : "false") +
    ",\"count\":" + fleetCount + ",\"want\":" + wantCount + ",\"mode\":" + fleetMode +
    ",\"prefix\":\"" + fleetPrefix + "\",\"ch\":" + CHANNEL +
    ",\"beacons\":" + beacons + ",\"ap\":\"" + AP_SSID + "\",\"mac\":\"" + m + "\"" +
    ",\"sched\":" + (schedEn ? "true" : "false") +
    ",\"schedOn\":\"" + onS + "\",\"schedOff\":\"" + offS + "\",\"jit\":" + jitMin +
    ",\"effOn\":\"" + effOnS + "\",\"effOff\":\"" + effOffS + "\"" +
    ",\"synced\":" + (synced() ? "true" : "false") + ",\"clock\":\"" + clk + "\"" +
    ",\"uptime\":\"" + String(up / 60) + "m\",\"ssids\":[";
  for (int i = 0; i < fleetCount; i++) { j += (i ? "," : ""); j += "\"" + String(fleet[i]) + "\""; }
  j += "]}";
  web.send(200, "application/json", j);
}

static void setupWeb() {
  web.on("/", []() { web.sendHeader("Cache-Control", "no-store"); web.send_P(200, "text/html", PAGE); });
  web.on("/api/state", []() { web.sendHeader("Cache-Control", "no-store"); jsonState(); });
  web.on("/api/fleet", []() {
    fleetMode = (uint8_t)constrain(web.arg("mode").toInt(), 0, 3);
    strlcpy(fleetPrefix, web.arg("prefix").c_str(), sizeof(fleetPrefix));
    sanitizePrefix(fleetPrefix);
    if (!fleetPrefix[0]) strlcpy(fleetPrefix, "wifi-lab", sizeof(fleetPrefix));
    wantCount = (uint8_t)constrain(web.arg("count").toInt(), 1, MAX_FLEET);
    prefs.putUChar("mode", fleetMode); prefs.putString("prefix", fleetPrefix);
    prefs.putUChar("want", wantCount);
    genFleet();
    web.send(200, "text/plain", "ok");
  });
  web.on("/api/regen", []() { genFleet(); web.send(200, "text/plain", "ok"); });
  web.on("/api/power", []() {
    power = web.arg("on") == "1"; prefs.putBool("power", power);
    web.send(200, "text/plain", "ok");
  });
  web.on("/api/sched", []() {
    schedEn = web.arg("en") == "1";
    onMin = (int16_t)constrain(web.arg("on").toInt(), 0, 1439);
    offMin = (int16_t)constrain(web.arg("off").toInt(), 0, 1439);
    jitMin = (uint8_t)constrain(web.arg("jit").toInt(), 0, 60);
    curDay = 0;                              // force jitter re-roll
    prefs.putBool("sen", schedEn); prefs.putUShort("onmin", (uint16_t)onMin);
    prefs.putUShort("offmin", (uint16_t)offMin); prefs.putUChar("jit", jitMin);
    web.send(200, "text/plain", "ok");
  });
  web.on("/api/settime", []() {
    long e = web.arg("e").toInt();
    if (e > 1700000000L) { clockEpoch = e; clockSyncMs = millis(); curDay = 0; }
    web.send(200, "text/plain", "ok");
  });
  web.begin();
}

// ---------- boot ----------
static void loadCfg() {
  prefs.begin("wifilab", false);
  fleetMode = prefs.getUChar("mode", 1);
  wantCount = prefs.getUChar("want", 32);
  prefs.getString("prefix", fleetPrefix, sizeof(fleetPrefix));
  if (!fleetPrefix[0]) strlcpy(fleetPrefix, "wifi-lab", sizeof(fleetPrefix));
  power = prefs.getBool("power", true);
  schedEn = prefs.getBool("sen", false);
  onMin = prefs.getUShort("onmin", 480); offMin = prefs.getUShort("offmin", 1380);
  jitMin = prefs.getUChar("jit", 0);
  LittleFS.begin(true);
  if (!loadFleetFile() || fleetCount > wantCount) genFleet();
  if (fleetCount > wantCount) fleetCount = wantCount;
}

void setup() {
  Serial.begin(115200); delay(300);
  Serial.println("\n[esp32-wifi-lab] v1 — beacon farm + console");
  loadCfg();

  WiFi.mode(WIFI_MODE_APSTA);                // console AP + raw-tx STA context
  WiFi.softAP(AP_SSID, AP_PASS, CHANNEL);
  esp_wifi_start();
  esp_wifi_set_promiscuous(true);
  ESP_ERROR_CHECK(esp_wifi_set_channel(CHANNEL, WIFI_SECOND_CHAN_NONE));
  WiFi.setTxPower(WIFI_POWER_19_5dBm);         // explicit max (2.4G legal limit)
  esp_wifi_config_80211_tx_rate(WIFI_IF_STA, WIFI_PHY_RATE_1M_L);
  esp_wifi_get_mac(WIFI_IF_STA, BASE_MAC);

  setupWeb();
  // WiFi firmware updates (the serial port on this board is flaky — see
  // docs/DESIGN.md; USB stays for the one-time flash, OTA for everything after)
  ArduinoOTA.setHostname("wifi-lab");
  ArduinoOTA.setPassword("wifilab");
  ArduinoOTA.begin();
  Serial.printf("console: join \"%s\" (pass %s) -> http://%s\n",
                AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
  Serial.printf("fleet: %d SSIDs, mode=%d, ch=%d\n", fleetCount, fleetMode, CHANNEL);
}

void loop() {
  ArduinoOTA.handle();
  web.handleClient();
  scheduleTick();
  // serial console: '0'-'3' fleet mode, 'r' regenerate (headless testing)
  // T<epoch> set clock | S schedule self-test (window now-90s..now+90s, jit 0)
  // s disable schedule
  while (Serial.available()) {
    char c = Serial.read();
    if (c >= '0' && c <= '3') { fleetMode = c - '0'; prefs.putUChar("mode", fleetMode); genFleet(); Serial.printf("[serial] mode=%d regen\n", fleetMode); }
    else if (c == 'r') { genFleet(); Serial.println("[serial] regen"); }
    else if (c == 'T') {
      String num; while (Serial.available()) { char d = Serial.read(); if (d >= '0' && d <= '9') num += d; }
      if (num.length() > 9) { clockEpoch = num.toInt(); clockSyncMs = millis(); curDay = 0; Serial.printf("[serial] clock=%lu\n", (unsigned long)clockEpoch); }
    }
    else if (c == 'S') {
      if (!synced()) { Serial.println("[serial] clock unsynced, T<epoch> first"); }
      else {
        time_t t = nowT(); struct tm tmv; localtime_r(&t, &tmv);
        int m = tmv.tm_hour * 60 + tmv.tm_min;
        onMin = (int16_t)(((m - 1) % 1440 + 1440) % 1440);
        offMin = (int16_t)((m + 1) % 1440 + 1440) % 1440;
        jitMin = 0; schedEn = true; curDay = 0;
        Serial.printf("[serial] sched self-test: on %02d:%02d off %02d:%02d (watch power flip)\n",
                      onMin/60, onMin%60, offMin/60, offMin%60);
      }
    }
    else if (c == 's') { schedEn = false; Serial.println("[serial] sched off"); }
  }
  if (power && fleetCount) {
    for (int i = 0; i < fleetCount; i++) {
      sendBeacon(fleet[i], i);
      beacons++;
      delay(2);               // real-AP beacon cadence (~10Hz/SSID)
    }
    static uint32_t lastRep = 0;
    if (millis() - lastRep > 10000) {
      lastRep = millis();
      Serial.printf("[stat] %s | %lu beacons | %d ssids | %s\n",
                    power ? "ON AIR" : "off", (unsigned long)beacons, fleetCount,
                    synced() ? "clock ok" : "clock unsynced");
    }
  } else delay(50);
}
