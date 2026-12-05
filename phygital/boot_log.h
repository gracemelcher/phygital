// Restart log: remembers the last 8 starts in flash, so after a run on battery we can
// plug into USB and see why each start ended (reset reason) and how far it got.
//
// At boot it prints the previous starts, e.g.
//   start 41: power on      | got to: MQTT connected  | ran 312 s | Wi-Fi at 6.1 s | MQTT at 8.0 s
//   start 42: brownout      | got to: Wi-Fi connected | ran 9 s   | Wi-Fi at 6.3 s | MQTT failed x1 (state -2)
#pragma once
#include <Preferences.h>
#include <esp_system.h>

namespace bootlog {

enum Stage : uint8_t { BOOTING = 0, SETUP_DONE, WIFI_UP, MQTT_UP };
const char* stageName[] = { "booting (setup)", "setup done", "Wi-Fi connected", "MQTT connected" };

struct Entry {
  uint32_t n;          // start number
  uint8_t  reason;     // esp_reset_reason() of this start
  uint8_t  stage;      // furthest it got
  int8_t   wifiStatus; // last WiFi.status() seen
  int8_t   rssi;       // signal when Wi-Fi came up
  int16_t  mqttState;  // last MQTT failure state
  uint16_t mqttFails;  // failed MQTT attempts
  uint32_t wifiMs, mqttMs, aliveMs;
  uint8_t  step;       // last startup step begun (see stepName)
};
const char* stepName[] = { "start", "load settings", "LED flash", "speaker on", "speaker silence", "sound AI memory",
                           "mic on", "radar 1", "radar 2", "radar 3", "Wi-Fi start", "startup beep", "setup done" };
const int NSTEPS = sizeof(stepName) / sizeof(stepName[0]);
const int N = 8;
Entry cur;
Entry prev[N];
int prevCount = 0;
unsigned long lastSave = 0;

const char* reasonName(int rr) {
  static const char* why[] = {"unknown","power on","reset pin/RST","software restart","crash (panic)","interrupt watchdog",
                              "task watchdog","other watchdog","deep sleep","BROWNOUT (power dipped)","SDIO","USB","JTAG"};
  return (rr >= 0 && rr <= 12) ? why[rr] : "unknown";
}

void save() {
  Preferences p; p.begin("bootlog", false);
  char key[4]; snprintf(key, sizeof(key), "e%d", (int)(cur.n % N));
  p.putBytes(key, &cur, sizeof(cur));
  p.end();
  lastSave = millis();
}

// Call first thing in setup(), after Serial.begin.
void start() {
  Preferences p; p.begin("bootlog", false);
  uint32_t n = p.getUInt("n", 0) + 1;
  p.putUInt("n", n);
  for (uint32_t k = (n > N ? n - N + 1 : 1); k < n; k++) {   // previous starts, oldest first
    char key[4]; snprintf(key, sizeof(key), "e%d", (int)(k % N));
    Entry e;
    if (p.getBytes(key, &e, sizeof(e)) == sizeof(e) && e.n == k) prev[prevCount++] = e;
  }
  p.end();
  memset(&cur, 0, sizeof(cur));
  cur.n = n; cur.reason = esp_reset_reason(); cur.mqttState = 0;
  save();

  Serial.println("---- previous starts (oldest first) ----");
  for (int i = 0; i < prevCount; i++) {
    const Entry& e = prev[i];
    Serial.printf("start %lu: %-24s | got to: %-16s | ran %lu s", (unsigned long)e.n, reasonName(e.reason),
                  e.stage < 4 ? stageName[e.stage] : "?", (unsigned long)(e.aliveMs / 1000));
    if (e.stage == BOOTING) Serial.printf(" | died during: %s (at %.1f s)", e.step < NSTEPS ? stepName[e.step] : "?", e.aliveMs / 1000.0);
    if (e.wifiMs) Serial.printf(" | Wi-Fi at %.1f s (%d dBm)", e.wifiMs / 1000.0, e.rssi);
    else          Serial.printf(" | Wi-Fi never connected (status %d)", e.wifiStatus);
    if (e.mqttMs) Serial.printf(" | MQTT at %.1f s", e.mqttMs / 1000.0);
    if (e.mqttFails) Serial.printf(" | MQTT failed x%u (state %d)", e.mqttFails, e.mqttState);
    Serial.println();
  }
  Serial.printf("this start: %lu, after %s\n", (unsigned long)n, reasonName(cur.reason));
  Serial.println("----------------------------------------");
}

// Call before each startup step; saved straight away so a power dip during it is recorded.
void step(uint8_t id) { cur.step = id; cur.aliveMs = millis(); save(); }

void setupDone() { cur.stage = SETUP_DONE; cur.aliveMs = millis(); save(); }

// Call every loop. Saves on each milestone, and every 10 s so we know how long it ran.
void tick(int wifiStatus, int rssi, bool mqttUp, int mqttFails, int mqttState) {
  bool milestone = false;
  cur.wifiStatus = wifiStatus;
  if (wifiStatus == 3 /* WL_CONNECTED */ && !cur.wifiMs) { cur.wifiMs = millis(); cur.rssi = rssi; if (cur.stage < WIFI_UP) cur.stage = WIFI_UP; milestone = true; }
  if (mqttUp && !cur.mqttMs) { cur.mqttMs = millis(); cur.stage = MQTT_UP; milestone = true; }
  if (mqttFails != cur.mqttFails) { cur.mqttFails = mqttFails; cur.mqttState = mqttState; milestone = true; }
  cur.aliveMs = millis();
  if (milestone || millis() - lastSave >= 10000) save();
}

}  // namespace bootlog
