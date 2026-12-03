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
#include <Preferences.h>
#include <time.h>
#include "esp_wifi.h"
#include "page.h"

static const char* AP_SSID  = "wifi-lab-console";
static const char* AP_PASS  = "wifilab1234";     // documented; console-only network
static const uint8_t CHANNEL = 6;
static const int    MAX_FLEET = 200;
static const char* FW_VER   = "v1.0.0";

// ---- state ----
Preferences prefs;
WebServer web(80);
static char fleet[MAX_FLEET][33];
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

static void sanitizePrefix(char* p) {
  // SSIDs are byte strings — UTF-8 (e.g. Chinese) is legal and phones render it.
  // Keep printable bytes, cap at 24, cut on a UTF-8 character boundary, trim spaces.
  size_t n = 0;
  for (char* c = p; *c && n < 27; c++) {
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
    } else randomWord(fleet[i], 33);
  }
  prefs.putBytes("fleet", fleet, fleetCount * 33);
  prefs.putUChar("fcount", fleetCount);
}

// ---------- raw beacon injection (v0 core) ----------
static void sendBeacon(const char* ssid, uint8_t idx) {
  uint8_t bssid[6];
  memcpy(bssid, BASE_MAC, 6);
  bssid[5] ^= idx;
  static const uint8_t BC[6] = {0xff,0xff,0xff,0xff,0xff,0xff};
  static const uint8_t RATES[] = {0x01, 0x08, 0x82,0x84,0x8b,0x96, 0x0c,0x12,0x18,0x24};
  uint8_t f[128]; int i = 0;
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

// ---------- schedule ----------
static void scheduleTick() {
  if (!schedEn || !synced()) return;
  time_t t = nowT();
  uint32_t day = (uint32_t)(t / 86400);
  if (day != curDay) {                       // per-day jitter re-roll
    curDay = day; onJit = rollJit(); offJit = rollJit();
  }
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
    fleetMode = (uint8_t)constrain(web.arg("mode").toInt(), 0, 2);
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
  fleetCount = prefs.getUChar("fcount", 0);
  size_t got = prefs.getBytes("fleet", fleet, MAX_FLEET * 33);
  if (got != (size_t)fleetCount * 33 || fleetCount == 0 || fleetCount > MAX_FLEET) genFleet();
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
  esp_wifi_config_80211_tx_rate(WIFI_IF_STA, WIFI_PHY_RATE_1M_L);
  esp_wifi_get_mac(WIFI_IF_STA, BASE_MAC);

  setupWeb();
  Serial.printf("console: join \"%s\" (pass %s) -> http://%s\n",
                AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
  Serial.printf("fleet: %d SSIDs, mode=%d, ch=%d\n", fleetCount, fleetMode, CHANNEL);
}

void loop() {
  web.handleClient();
  scheduleTick();
  if (power && fleetCount) {
    for (int i = 0; i < fleetCount; i++) {
      sendBeacon(fleet[i], i);
      beacons++;
      delay(4);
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
