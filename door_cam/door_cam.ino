/*
  Door Cam
  ESP32-S3 WROOM CAM (N16R8) + OV5640 + RXB6 433MHz receiver + microSD
  433MHz door sensor -> photo burst -> save to SD -> Telegram alert with photos

  ARDUINO IDE SETTINGS (Tools menu)
    Board:            ESP32S3 Dev Module   (esp32 by Espressif, v3.x)
    PSRAM:            OPI PSRAM
    Flash Size:       16MB (128Mb)
    Partition Scheme: 16M Flash (3MB APP/9.9MB FATFS)
    USB CDC On Boot:  Enabled   (so Serial Monitor works over USB-C)

  SECRETS
    Copy secrets.example.h to secrets.h and fill in Wi-Fi + Telegram details.

  LIBRARIES (Library Manager)
    ArduinoJson by Benoit Blanchon (v7)
    rc-switch by sui77

  WIRING (RXB6)
    RXB6 +5V  -> board 3V3   (3.3V keeps DATA safe for the ESP32)
    RXB6 GND  -> board GND
    RXB6 DATA -> GPIO 14
    RXB6 DER  -> not connected
    RXB6 ANT  -> 433MHz spring antenna (or 17.3 cm straight wire)
    C1 100uF + C2 100nF across RXB6 +5V and GND, close to the module
    Diagram: docs/door_cam_diagram.png

  TELEGRAM COMMANDS
    /arm      start watching
    /disarm   stop watching
    /status   armed state, PSRAM, SD space, uptime
    /photo    take one photo now (handy for aiming the camera)
    /codes    show the last 5 radio codes heard (for learning new sensors)

  LOW POWER MODE (LOW_POWER = true)
    CPU idles at 80 MHz, Wi-Fi naps between router beacons, and the camera is
    switched off between events. On a trigger it wakes the camera (about 2 s
    including exposure settling), takes the burst, then powers it down again.
    Telegram commands are checked every 30 s instead of every 5 s.
*/

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "esp_camera.h"
#include "FS.h"
#include "SD_MMC.h"
#include "time.h"
#include <RCSwitch.h>

// ---------------- USER SETTINGS ----------------
#include "secrets.h"   // Wi-Fi + Telegram credentials (not committed, see secrets.example.h)

const int   RF_PIN            = 14;

// 433MHz sensor codes from rf_learn (confirmed)
const unsigned long CODE_OPEN      = 12678531;   // 0xC17583
const unsigned long CODE_CLOSED    = 12678537;   // 0xC17589
const unsigned long CODE_VIBRATION = 0;          // knock code, 0 = not learned yet

const bool PHOTOS_ON_VIBRATION = true;   // false = text alert only on knocks
const bool NOTIFY_ON_CLOSE     = true;   // silent "door closed" message
const int   BURST_COUNT       = 5;          // photos per event
const int   BURST_GAP_MS      = 3000;       // gap between photos
const unsigned long COOLDOWN_MS   = 30UL * 1000;        // min gap between photo bursts
const unsigned long REPEAT_MS     = 1500;               // sensor repeats each code, ignore copies
const unsigned long POLL_MS       = 30UL * 1000;        // check Telegram commands (each check costs a TLS connection)

const bool LOW_POWER          = true;   // false = always-on camera, full speed CPU
const int  CPU_IDLE_MHZ       = 80;     // 80, 160 or 240
const unsigned long CAM_SETTLE_MS = 1500;  // let auto exposure settle after the camera wakes
const unsigned long HEARTBEAT_MS  = 6UL * 3600 * 1000;  // silent "alive" every 6 h
const long  GMT_OFFSET_SEC    = 8 * 3600;   // Malaysia, UTC+8
framesize_t PHOTO_SIZE        = FRAMESIZE_UXGA;  // 1600x1200. Try FRAMESIZE_QSXGA for full 5MP
// ------------------------------------------------

// Camera pins: Freenove style ESP32-S3 WROOM CAM (the common dual USB-C board)
#define PWDN_GPIO_NUM  -1
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM  15
#define SIOD_GPIO_NUM   4
#define SIOC_GPIO_NUM   5
#define Y9_GPIO_NUM    16
#define Y8_GPIO_NUM    17
#define Y7_GPIO_NUM    18
#define Y6_GPIO_NUM    12
#define Y5_GPIO_NUM    10
#define Y4_GPIO_NUM     8
#define Y3_GPIO_NUM     9
#define Y2_GPIO_NUM    11
#define VSYNC_GPIO_NUM  6
#define HREF_GPIO_NUM   7
#define PCLK_GPIO_NUM  13

// SD card pins on the same board (1-bit SD_MMC)
#define SD_CLK  39
#define SD_CMD  38
#define SD_D0   40

RCSwitch rf = RCSwitch();
unsigned long recentCodes[5] = {0};
int recentIdx = 0;
bool armed = true;
bool sdOk = false;
long tgOffset = 0;
unsigned long lastEvent = 0, lastPoll = 0, lastBeat = 0, bootTime = 0;

struct Shot { uint8_t* buf; size_t len; };


// ---------- helpers ----------
String timestamp(const char* fmt) {
  struct tm t;
  if (!getLocalTime(&t, 100)) return String("t") + String(millis());
  char out[40];
  strftime(out, sizeof(out), fmt, &t);
  return String(out);
}

void ensureWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 10000) delay(250);
}

bool tgSendMessage(const String& text, bool silent = false) {
  ensureWiFi();
  if (WiFi.status() != WL_CONNECTED) return false;
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.begin(client, String("https://api.telegram.org/bot") + BOT_TOKEN + "/sendMessage");
  http.addHeader("Content-Type", "application/json");
  JsonDocument doc;
  doc["chat_id"] = CHAT_ID;
  doc["text"] = text;
  doc["disable_notification"] = silent;
  String body;
  serializeJson(doc, body);
  int code = http.POST(body);
  http.end();
  return code == 200;
}

bool tgSendPhoto(const uint8_t* buf, size_t len, const String& caption, bool silent) {
  ensureWiFi();
  if (WiFi.status() != WL_CONNECTED) return false;
  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(20);
  if (!client.connect("api.telegram.org", 443)) return false;

  String b = "----DoorCamBoundary7MA4YWxk";
  String head = "--" + b + "\r\nContent-Disposition: form-data; name=\"chat_id\"\r\n\r\n" + CHAT_ID + "\r\n";
  if (caption.length())
    head += "--" + b + "\r\nContent-Disposition: form-data; name=\"caption\"\r\n\r\n" + caption + "\r\n";
  if (silent)
    head += "--" + b + "\r\nContent-Disposition: form-data; name=\"disable_notification\"\r\n\r\ntrue\r\n";
  head += "--" + b + "\r\nContent-Disposition: form-data; name=\"photo\"; filename=\"door.jpg\"\r\n"
          "Content-Type: image/jpeg\r\n\r\n";
  String tail = "\r\n--" + b + "--\r\n";

  client.print(String("POST /bot") + BOT_TOKEN + "/sendPhoto HTTP/1.1\r\n"
               "Host: api.telegram.org\r\n"
               "Content-Type: multipart/form-data; boundary=" + b + "\r\n"
               "Content-Length: " + String(head.length() + len + tail.length()) + "\r\n"
               "Connection: close\r\n\r\n");
  client.print(head);
  size_t sent = 0;
  while (sent < len) {
    size_t n = min((size_t)4096, len - sent);
    size_t w = client.write(buf + sent, n);
    if (w == 0) { client.stop(); return false; }
    sent += w;
  }
  client.print(tail);

  unsigned long t = millis();
  while (client.connected() && !client.available() && millis() - t < 15000) delay(10);
  String status = client.readStringUntil('\n');
  client.stop();
  return status.indexOf(" 200") > 0;
}

// ---------- camera ----------
bool initCamera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer   = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM;  c.pin_d1 = Y3_GPIO_NUM;  c.pin_d2 = Y4_GPIO_NUM;  c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM;  c.pin_d5 = Y7_GPIO_NUM;  c.pin_d6 = Y8_GPIO_NUM;  c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM;  c.pin_pclk = PCLK_GPIO_NUM;
  c.pin_vsync = VSYNC_GPIO_NUM; c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM; c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM;  c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size   = PHOTO_SIZE;
  c.jpeg_quality = 10;              // lower number = better quality
  c.fb_count     = 2;
  c.fb_location  = CAMERA_FB_IN_PSRAM;
  c.grab_mode    = CAMERA_GRAB_LATEST;

  if (esp_camera_init(&c) != ESP_OK) return false;

  sensor_t* s = esp_camera_sensor_get();
  // Orientation (tested on the CameraWebServer stream)
  s->set_vflip(s, 1);
  s->set_hmirror(s, 0);

  // Image tuning that looked good in the CameraWebServer test
  s->set_brightness(s, 0);
  s->set_contrast(s, 0);
  s->set_saturation(s, 0);
  s->set_sharpness(s, 0);
  s->set_denoise(s, 4);              // web UI "De-Noise" slider, mid
  s->set_ae_level(s, 0);             // web UI "Exposure Level"
  s->set_gainceiling(s, (gainceiling_t)200);  // web UI "Gainceiling", a bit under mid
  s->set_aec2(s, 1);                 // web UI "Night Mode" on
  s->set_whitebal(s, 1);             // AWB on
  s->set_exposure_ctrl(s, 1);        // AEC on
  s->set_gain_ctrl(s, 1);            // AGC on
  s->set_lenc(s, 1);                 // lens correction on
  s->set_bpc(s, 1);
  s->set_wpc(s, 1);
  s->set_raw_gma(s, 1);
  return true;
}

// ---------- power management ----------
bool camOn = false;

void cpuFull() { if (LOW_POWER) setCpuFrequencyMhz(240); }
void cpuIdle() { if (LOW_POWER) setCpuFrequencyMhz(CPU_IDLE_MHZ); }

void restartRadio() {
  // the camera driver can reset GPIO interrupt handling, so re-attach the receiver
  rf.disableReceive();
  rf.enableReceive(digitalPinToInterrupt(RF_PIN));
}

bool cameraOn() {
  if (camOn) return true;
  cpuFull();
  camOn = initCamera();
  restartRadio();
  if (camOn) {
    unsigned long t = millis();
    while (millis() - t < CAM_SETTLE_MS) {     // discard frames while exposure settles
      camera_fb_t* fb = esp_camera_fb_get();
      if (fb) esp_camera_fb_return(fb);
    }
  }
  return camOn;
}

void cameraOff() {
  if (!LOW_POWER || !camOn) return;
  sensor_t* s = esp_camera_sensor_get();
  if (s) s->set_reg(s, 0x3008, 0xff, 0x42);  // OV5640 software standby
  esp_camera_deinit();
  camOn = false;
  restartRadio();
}

// Takes the burst into PSRAM first (fast), so evidence exists before any network work
int captureBurst(Shot* shots, int count) {
  for (int i = 0; i < 2; i++) {               // drop stale frames
    camera_fb_t* fb = esp_camera_fb_get();
    if (fb) esp_camera_fb_return(fb);
  }
  int got = 0;
  for (int i = 0; i < count; i++) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) continue;
    uint8_t* copy = (uint8_t*)ps_malloc(fb->len);
    if (copy) {
      memcpy(copy, fb->buf, fb->len);
      shots[got++] = { copy, fb->len };
    }
    esp_camera_fb_return(fb);
    if (i < count - 1) delay(BURST_GAP_MS);
  }
  return got;
}

void saveToSD(Shot* shots, int n, const String& stamp) {
  if (!sdOk) return;
  String dir = "/" + timestamp("%Y-%m-%d");
  SD_MMC.mkdir(dir);
  for (int i = 0; i < n; i++) {
    String path = dir + "/" + stamp + "_" + String(i + 1) + ".jpg";
    File f = SD_MMC.open(path, FILE_WRITE);
    if (f) { f.write(shots[i].buf, shots[i].len); f.close(); }
  }
}

void handleEvent(const char* reason) {
  Shot shots[BURST_COUNT];
  String stamp = timestamp("%H-%M-%S");
  String nice  = timestamp("%d %b %H:%M:%S");

  cpuFull();
  tgSendMessage(String(reason) + " at " + nice + ", taking photos...");   // instant alert

  if (!cameraOn()) {
    tgSendMessage("⚠️ Camera failed to start, no photos taken");
    cpuIdle();
    return;
  }
  int n = captureBurst(shots, BURST_COUNT);
  cameraOff();                                  // sensor off before the slow uploads
  saveToSD(shots, n, stamp);

  for (int i = 0; i < n; i++) {
    bool ok = tgSendPhoto(shots[i].buf, shots[i].len,
                          i == 0 ? nice : String(""), i > 0);
    if (!ok) Serial.printf("Upload %d failed (saved on SD)\n", i + 1);
    free(shots[i].buf);
  }
  cpuIdle();
}

// ---------- Telegram commands ----------
String statusText() {
  String s = armed ? "🟢 Armed" : "⚪ Disarmed";
  s += "\nPSRAM: " + String(ESP.getPsramSize() / 1024 / 1024) + " MB";
  if (sdOk) {
    uint64_t freeMB = (SD_MMC.totalBytes() - SD_MMC.usedBytes()) / (1024 * 1024);
    s += "\nSD free: " + String((uint32_t)freeMB) + " MB";
  } else {
    s += "\nSD: not detected";
  }
  s += "\nUptime: " + String((millis() - bootTime) / 3600000) + " h";
  s += "\nWi-Fi RSSI: " + String(WiFi.RSSI()) + " dBm";
  s += "\nTrigger: 433MHz door sensor";
  s += String("\nPower: ") + (LOW_POWER ? "low power (CPU " + String(getCpuFrequencyMhz()) + " MHz)" : "full");
  return s;
}

void pollTelegram() {
  ensureWiFi();
  if (WiFi.status() != WL_CONNECTED) return;
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.begin(client, String("https://api.telegram.org/bot") + BOT_TOKEN +
                     "/getUpdates?timeout=0&limit=5&offset=" + String(tgOffset));
  int code = http.GET();
  if (code != 200) { http.end(); return; }
  String payload = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, payload)) return;
  for (JsonObject u : doc["result"].as<JsonArray>()) {
    tgOffset = u["update_id"].as<long>() + 1;
    String from = u["message"]["chat"]["id"].as<String>();
    String text = u["message"]["text"].as<String>();
    if (from != CHAT_ID) continue;               // ignore strangers

    if (text == "/arm")         { armed = true;  tgSendMessage("🟢 Armed"); }
    else if (text == "/disarm") { armed = false; tgSendMessage("⚪ Disarmed"); }
    else if (text == "/status") { tgSendMessage(statusText()); }
    else if (text == "/photo")  { handleEvent("Manual photo"); }
    else if (text == "/codes") {
      String m = "Last radio codes heard:";
      for (int i = 0; i < 5; i++) {
        unsigned long c = recentCodes[(recentIdx + 4 - i) % 5];
        if (c) m += "\n" + String(c);
      }
      tgSendMessage(m);
    }
  }
}

// ---------- setup / loop ----------
void setup() {
  Serial.begin(115200);
  rgbLedWrite(48, 0, 0, 0);   // onboard RGB LED off (use neopixelWrite if this doesn't compile)
  pinMode(2, OUTPUT);
  digitalWrite(2, LOW);       // IO2 LED off
  delay(1500);
  bootTime = millis();


  if (!psramFound()) Serial.println("WARNING: no PSRAM. Check Tools > PSRAM = OPI PSRAM");

  bool camOk = initCamera();
  camOn = camOk;
  Serial.println(camOk ? "Camera OK" : "Camera FAILED (check pins / ribbon cable)");

  SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0);
  sdOk = SD_MMC.begin("/sdcard", true);         // true = 1-bit mode
  Serial.println(sdOk ? "SD OK" : "SD not found");

  // Start the radio AFTER the camera, so the camera driver's interrupt
  // setup can't override the receiver's interrupt
  rf.enableReceive(digitalPinToInterrupt(RF_PIN));
  Serial.printf("433MHz receiver ready on GPIO %d\n", RF_PIN);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  ensureWiFi();
  configTime(GMT_OFFSET_SEC, 0, "pool.ntp.org", "time.google.com");

  tgSendMessage(String("📷 Door cam online\n") + statusText() +
                "\nCamera: " + (camOk ? "OK" : "FAILED"));

  if (LOW_POWER) {
    cameraOff();
    WiFi.setSleep(WIFI_PS_MAX_MODEM);           // radio naps between beacons, stays connected
    cpuIdle();
    Serial.printf("Low power mode: CPU %d MHz, camera off until triggered\n", CPU_IDLE_MHZ);
  }
  lastBeat = millis();
}

void loop() {
  unsigned long now = millis();

  if (rf.available()) {
    unsigned long code = rf.getReceivedValue();
    rf.resetAvailable();

    static unsigned long lastCode = 0, lastCodeTime = 0;
    bool repeat = (code == lastCode && now - lastCodeTime < REPEAT_MS);
    lastCode = code;
    lastCodeTime = now;

    if (code != 0 && !repeat) {
      recentCodes[recentIdx] = code;
      recentIdx = (recentIdx + 1) % 5;
      Serial.printf("Radio code: %lu\n", code);

      bool cooled = lastEvent == 0 || now - lastEvent > COOLDOWN_MS;

      if (code == CODE_OPEN) {
        if (armed && cooled) { lastEvent = now; handleEvent("🚪 Door opened"); }
      }
      else if (CODE_VIBRATION != 0 && code == CODE_VIBRATION) {
        if (armed) {
          if (PHOTOS_ON_VIBRATION && cooled) { lastEvent = now; handleEvent("⚠️ Vibration on the door"); }
          else tgSendMessage("⚠️ Vibration on the door at " + timestamp("%H:%M:%S"));
        }
      }
      else if (code == CODE_CLOSED) {
        if (armed && NOTIFY_ON_CLOSE)
          tgSendMessage("🔒 Door closed at " + timestamp("%H:%M:%S"), true);
      }
      // Any other code (neighbours' remotes, doorbells) is ignored but kept for /codes
    }
  }

  if (now - lastPoll > POLL_MS) { lastPoll = now; pollTelegram(); }

  if (now - lastBeat > HEARTBEAT_MS) {
    lastBeat = now;
    tgSendMessage("💓 Alive\n" + statusText(), true);
  }

  delay(20);
}
