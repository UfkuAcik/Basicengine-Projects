#include "ota_hal.h"

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <EEPROM.h>
#include <ESP8266HTTPUpdateServer.h>
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <SdFat.h>
#include <Updater.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <user_interface.h>

#include "hal/board_pins.h"
#include "hal/spi_bus.h"
#include "hal/tiny_font.h"

namespace {
constexpr uint16_t EepromSize = 256;
constexpr uint32_t ConfigMagic = 0xBE202602UL;
constexpr uint32_t StaTimeoutMs = 10000UL;
constexpr uint8_t MaxSdFirmwares = 9;
constexpr size_t SdFlashChunkBytes = 2048;

constexpr uint8_t ColBlack = 0x00;
constexpr uint8_t ColWhite = 0xFF;
constexpr uint8_t ColBlue = 0x78;
constexpr uint8_t ColCyan = 0x1D;
constexpr uint8_t ColGreen = 0x9C;
constexpr uint8_t ColYellow = 0x87;
constexpr uint8_t ColRed = 0xE2;
constexpr uint8_t ColGray = 0x05;

struct SharedReceiverConfig {
  uint32_t magic;
  uint8_t useAp;
  uint8_t palMode;
  uint8_t spiMhz;
  uint8_t hudEnabled;
  char ssid[33];
  char pass[65];
  uint32_t crc32;
};

struct SdFirmwareEntry {
  char name[36];
  char fullPath[52];
  uint32_t sizeBytes;
};

// Heap-allocated only while OTA mode is active so normal projects pay 0 bytes
// of static RAM overhead.
struct OtaSession {
  SdFs sd;
  bool sdMounted = false;
  SdFirmwareEntry entries[MaxSdFirmwares];
  uint8_t entryCount = 0;
  uint8_t flashChunk[SdFlashChunkBytes];

  bool uploadSaveToSd = false;
  bool uploadSdOpen = false;
  bool uploadOtaOk = false;
  FsFile uploadSdFile;
  char uploadSdPath[56];
  size_t uploadBytes = 0;
};

uint32_t otaCrc32(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xEDB88320UL & (0U - (crc & 1U)));
    }
  }
  return crc ^ 0xFFFFFFFFUL;
}

bool readStoredWifi(SharedReceiverConfig& out) {
  EEPROM.begin(EepromSize);
  EEPROM.get(0, out);
  const uint32_t expected = otaCrc32(
      reinterpret_cast<const uint8_t*>(&out),
      offsetof(SharedReceiverConfig, crc32));
  if (out.magic != ConfigMagic || out.crc32 != expected) {
    return false;
  }
  out.ssid[sizeof(out.ssid) - 1] = '\0';
  out.pass[sizeof(out.pass) - 1] = '\0';
  return out.ssid[0] != '\0' && strncmp(out.ssid, "YOUR_", 5) != 0;
}

bool endsWithBin(const char* name) {
  const size_t len = strlen(name);
  return len > 4 && strcasecmp(name + len - 4, ".bin") == 0;
}

void sanitizeFilename(const char* src, char* dst, size_t dstSize) {
  size_t out = 0;
  for (size_t i = 0; src[i] != '\0' && out + 1 < dstSize; ++i) {
    char c = src[i];
    if (c == '/' || c == '\\') {
      out = 0;
      continue;
    }
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') {
      dst[out++] = c;
    } else {
      dst[out++] = '_';
    }
  }
  dst[out] = '\0';
  if (out == 0) {
    strncpy(dst, "uploaded.bin", dstSize - 1);
    dst[dstSize - 1] = '\0';
  }
}

bool mountSdInternal(OtaSession& s) {
  if (s.sdMounted) {
    return true;
  }
  if (!s.sd.begin(SdSpiConfig(BoardPins::MicroSdCs, SHARED_SPI, SD_SCK_MHZ(10)))) {
    if (!s.sd.begin(SdSpiConfig(BoardPins::MicroSdCs, SHARED_SPI, SD_SCK_MHZ(4)))) {
      return false;
    }
  }
  s.sdMounted = true;
  return true;
}

void scanDirForBins(OtaSession& s, const char* dirPath) {
  FsFile dir = s.sd.open(dirPath, O_RDONLY);
  if (!dir || !dir.isDirectory()) {
    if (dir) {
      dir.close();
    }
    return;
  }

  FsFile entry;
  char nameBuf[64];
  while (s.entryCount < MaxSdFirmwares && entry.openNext(&dir, O_RDONLY)) {
    if (!entry.isDirectory()) {
      nameBuf[0] = '\0';
      entry.getName(nameBuf, sizeof(nameBuf));
      const uint64_t sz = entry.fileSize();
      if (nameBuf[0] != '\0' && nameBuf[0] != '.' && endsWithBin(nameBuf) &&
          sz > 10240ULL && sz <= static_cast<uint64_t>(ESP.getFreeSketchSpace())) {
        SdFirmwareEntry& slot = s.entries[s.entryCount];
        strncpy(slot.name, nameBuf, sizeof(slot.name) - 1);
        slot.name[sizeof(slot.name) - 1] = '\0';
        if (strcmp(dirPath, "/") == 0) {
          snprintf(slot.fullPath, sizeof(slot.fullPath), "/%s", nameBuf);
        } else {
          snprintf(slot.fullPath, sizeof(slot.fullPath), "%s/%s", dirPath, nameBuf);
        }
        slot.sizeBytes = static_cast<uint32_t>(sz);
        ++s.entryCount;
      }
    }
    entry.close();
    yield();
  }
  dir.close();
}

void scanSdFirmwares(OtaSession& s) {
  s.entryCount = 0;
  if (!SpiBus::acquireSdBus()) {
    Serial.println(F("[OTA_SD] SPI bus busy"));
    return;
  }

  s.sdMounted = false;
  if (mountSdInternal(s)) {
    scanDirForBins(s, "/fw");
    if (s.entryCount == 0) {
      scanDirForBins(s, "/");
    }
    Serial.printf("[OTA_SD] Mounted; found %u firmware .bin file(s)\n",
                  static_cast<unsigned>(s.entryCount));
  } else {
    Serial.println(F("[OTA_SD] No MicroSD card mounted"));
  }
  SpiBus::releaseSdBus();
}

void drawOtaProgress(Vs23s010Hal& v, const char* label, uint32_t done,
                     uint32_t total) {
  const uint8_t pct = total ? static_cast<uint8_t>((done * 100ULL) / total) : 0;
  char line[36];
  snprintf(line, sizeof(line), "%s %3u%%", label, static_cast<unsigned>(pct));
  v.fillRect(4, 152, 248, 24, ColBlack);
  drawText(6, 154, line, ColYellow, ColBlack);
  v.fillRect(6, 164, 244, 10, ColBlue);
  const uint16_t fillW = static_cast<uint16_t>((240UL * pct) / 100UL);
  if (fillW > 0) {
    v.fillRect(8, 166, fillW, 6, ColGreen);
  }
  v.swapBuffers();
}

void drawLauncherScreen(OtaSession& s, Vs23s010Hal& v, bool isAp,
                        const IPAddress& ip, const char* hostname,
                        const char* statusText, uint8_t statusColor) {
  v.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColBlack);
  v.fillRect(0, 0, Vs23s010Hal::Width, 14, ColBlue);
  drawText(4, 3, "BASIC ENGINE OTA & SD LAUNCHER", ColWhite, ColBlue);

  char line[44];
  snprintf(line, sizeof(line), "%s %u.%u.%u.%u  %s.LOCAL",
           isAp ? "AP" : "STA",
           static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
           static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]),
           hostname);
  drawText(4, 18, line, ColGreen, ColBlack);

  snprintf(line, sizeof(line), "WEB: HTTP://%u.%u.%u.%u/",
           static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
           static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]));
  drawText(4, 28, line, ColCyan, ColBlack);

  if (isAp) {
    drawText(4, 38, "AP: BASICENGINE-OTA / BASICENGINE", ColYellow, ColBlack);
  } else {
    drawText(4, 38, statusText, statusColor, ColBlack);
  }

  v.fillRect(0, 48, Vs23s010Hal::Width, 1, ColGray);
  drawText(4, 52, "MICROSD /FW/*.BIN (1-9 TO FLASH):", ColYellow, ColBlack);

  if (s.entryCount == 0) {
    drawText(4, 68, "  NO /FW/*.BIN FOUND ON SD", ColGray, ColBlack);
    drawText(4, 80, "  COPY .BIN TO /FW/ OR UPLOAD", ColGray, ColBlack);
    drawText(4, 92, "  VIA WEB UI WITH SAVE-TO-SD", ColGray, ColBlack);
  } else {
    for (uint8_t i = 0; i < s.entryCount; ++i) {
      char shortName[28];
      strncpy(shortName, s.entries[i].name, 26);
      shortName[26] = '\0';
      snprintf(line, sizeof(line), "%u:%s (%luK)",
               static_cast<unsigned>(i + 1),
               shortName,
               static_cast<unsigned long>(s.entries[i].sizeBytes / 1024UL));
      drawText(4, static_cast<uint16_t>(64 + i * 9), line, ColWhite, ColBlack);
    }
  }

  drawText(4, 154, statusText, statusColor, ColBlack);
  v.fillRect(0, 179, Vs23s010Hal::Width, 13, ColBlue);
  drawText(4, 182, "1-9:SD FLASH  R:RESCAN  ESC:BOOT", ColYellow, ColBlue);
  v.swapBuffers();
}

bool flashFromSd(OtaSession& s, Vs23s010Hal& video, const char* path) {
  Serial.printf("[OTA_SD] Flashing %s...\n", path);

  if (!SpiBus::acquireSdBus()) {
    return false;
  }
  if (!mountSdInternal(s)) {
    SpiBus::releaseSdBus();
    return false;
  }
  FsFile file = s.sd.open(path, O_RDONLY);
  if (!file || file.isDirectory()) {
    if (file) {
      file.close();
    }
    SpiBus::releaseSdBus();
    return false;
  }

  const uint32_t totalSize = static_cast<uint32_t>(file.fileSize());
  SpiBus::releaseSdBus();

  if (totalSize < 10240UL || totalSize > ESP.getFreeSketchSpace()) {
    Serial.printf("[OTA_SD] Invalid size=%lu\n", static_cast<unsigned long>(totalSize));
    if (SpiBus::acquireSdBus()) {
      file.close();
      SpiBus::releaseSdBus();
    }
    return false;
  }

  if (!Update.begin(totalSize)) {
    Serial.printf("[OTA_SD] Update.begin failed err=%u\n",
                  static_cast<unsigned>(Update.getError()));
    if (SpiBus::acquireSdBus()) {
      file.close();
      SpiBus::releaseSdBus();
    }
    return false;
  }

  drawOtaProgress(video, "SD FLASH:", 0, totalSize);
  uint32_t writtenTotal = 0;
  uint8_t lastBucket = 0;
  bool ok = true;

  while (writtenTotal < totalSize) {
    int readLen = 0;
    if (!SpiBus::acquireSdBus()) {
      ok = false;
      break;
    }
    readLen = file.read(s.flashChunk, sizeof(s.flashChunk));
    SpiBus::releaseSdBus();

    if (readLen <= 0) {
      ok = false;
      break;
    }

    if (Update.write(s.flashChunk, static_cast<size_t>(readLen)) !=
        static_cast<size_t>(readLen)) {
      ok = false;
      break;
    }
    writtenTotal += static_cast<uint32_t>(readLen);
    const uint8_t bucket =
        static_cast<uint8_t>((writtenTotal * 10ULL) / totalSize);
    if (bucket != lastBucket || writtenTotal >= totalSize) {
      lastBucket = bucket;
      drawOtaProgress(video, "SD FLASH:", writtenTotal, totalSize);
    }
    yield();
  }

  if (SpiBus::acquireSdBus()) {
    file.close();
    SpiBus::releaseSdBus();
  }

  if (ok && Update.end(true)) {
    Serial.println(F("[OTA_SD] Flash OK! Rebooting..."));
    video.fillRect(4, 152, 248, 24, ColBlack);
    drawText(6, 156, "FLASH OK! REBOOTING...", ColGreen, ColBlack);
    video.swapBuffers();
    delay(450);
    ESP.restart();
    return true;
  }

  Serial.printf("[OTA_SD] Flash failed err=%u\n",
                static_cast<unsigned>(Update.getError()));
  Update.end();
  return false;
}

String buildPortalHtml(OtaSession& s, bool isAp, const IPAddress& ip,
                       const char* hostname) {
  String html;
  html.reserve(2400);
  html += F("<!doctype html><html lang='en'><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>BASIC Engine OTA &amp; SD Launcher</title><style>"
            "body{margin:0;background:#0b0f17;color:#f1f5f9;font-family:system-ui,sans-serif;padding:20px}"
            ".wrap{max-width:600px;margin:0 auto}"
            ".card{background:#121824;border:1px solid #1f293b;border-radius:12px;padding:18px;margin-bottom:14px}"
            "h1{font-size:20px;margin:0 0 4px}h2{font-size:13px;color:#93c5fd;text-transform:uppercase;margin:0 0 12px}"
            ".sub{color:#94a3b8;font-size:12px;margin:0 0 14px}"
            ".item{display:flex;justify-content:space-between;align-items:center;padding:8px 10px;background:#0d121b;border:1px solid #1f293b;border-radius:8px;margin-bottom:8px;gap:8px}"
            ".meta{font-family:ui-monospace,Consolas,monospace;font-size:13px;word-break:break-all}"
            "button,a.btn{display:inline-block;background:#3b82f6;color:#fff;border:0;border-radius:8px;padding:8px 14px;font-size:13px;font-weight:600;cursor:pointer;text-decoration:none}"
            "button.alt,a.alt{background:#1e293b;color:#cbd5e1}"
            "input[type=file]{display:block;width:100%;margin:8px 0 12px;color:#cbd5e1}"
            "</style></head><body><div class='wrap'>"
            "<h1>BASIC Engine OTA &amp; SD Launcher</h1><p class='sub'>");
  html += isAp ? "SoftAP" : "STA";
  html += " &middot; ";
  html += ip.toString();
  html += " &middot; ";
  html += hostname;
  html += F(".local</p><div class='card'><h2>MicroSD Firmware Library (/fw/*.bin)</h2>");

  if (s.entryCount == 0) {
    html += F("<p class='sub'>No .bin firmware files found on MicroSD (/fw/ or /). Upload one below with Save-to-SD checked.</p>");
  } else {
    for (uint8_t i = 0; i < s.entryCount; ++i) {
      html += F("<div class='item'><span class='meta'>");
      html += s.entries[i].fullPath;
      html += " (";
      html += String(s.entries[i].sizeBytes / 1024UL);
      html += F(" KB)</span><form method='post' action='/sd-flash' style='margin:0'>"
                "<input type='hidden' name='path' value='");
      html += s.entries[i].fullPath;
      html += F("'><button type='submit'>Flash</button></form></div>");
    }
  }
  html += F("<form method='post' action='/sd-rescan' style='margin-top:8px'>"
            "<button type='submit' class='alt'>Rescan MicroSD</button></form></div>"
            "<div class='card'><h2>Upload Firmware (.bin)</h2>"
            "<form method='post' action='/upload' enctype='multipart/form-data'>"
            "<label style='font-size:13px'><input type='checkbox' name='save_sd' value='1' checked> "
            "Save copy to MicroSD <code>/fw/</code> for offline switching</label>"
            "<input type='file' name='firmware' accept='.bin' required>"
            "<button type='submit'>Flash Firmware</button> "
            "<a class='btn alt' href='/update'>Legacy /update</a></form></div>"
            "<div class='card'><h2>ArduinoOTA / PlatformIO</h2>"
            "<p class='meta'>pio run -e retro_game -t upload --upload-port ");
  html += ip.toString();
  html += F("</p></div></div></body></html>");
  return html;
}
} // namespace

void OtaHal::runOtaPortal(Vs23s010Hal& video, Ps2Hal& keyboard,
                          const char* hostname) {
  OtaSession* sessionPtr = new OtaSession();
  if (!sessionPtr) {
    Serial.println(F("[OTA] Out of heap"));
    ESP.restart();
    return;
  }
  OtaSession& s = *sessionPtr;

  SharedReceiverConfig saved;
  const bool hasSavedWifi = readStoredWifi(saved);

  Serial.println(F("[OTA] Entering Universal OTA & MicroSD Launcher..."));
  scanSdFirmwares(s);

  WiFi.hostname(hostname);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  wifi_set_sleep_type(NONE_SLEEP_T);

  bool runningAp = false;
  if (hasSavedWifi && !saved.useAp) {
    video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColBlack);
    video.fillRect(0, 0, Vs23s010Hal::Width, 14, ColBlue);
    drawText(4, 3, "BASIC ENGINE OTA & SD LAUNCHER", ColWhite, ColBlue);
    drawText(6, 36, "CONNECTING TO SAVED WI-FI:", ColYellow, ColBlack);
    drawText(6, 54, saved.ssid, ColCyan, ColBlack);
    video.swapBuffers();

    WiFi.mode(WIFI_STA);
    WiFi.begin(saved.ssid, saved.pass);
    const uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - t0 < StaTimeoutMs)) {
      delay(200);
      yield();
    }
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println(F("[OTA] STA timeout; falling back to SoftAP"));
      runningAp = true;
    }
  } else {
    runningAp = true;
  }

  if (runningAp) {
    WiFi.mode(WIFI_AP);
    const IPAddress apIp(192, 168, 4, 1);
    const IPAddress apSubnet(255, 255, 255, 0);
    WiFi.softAPConfig(apIp, apIp, apSubnet);
    WiFi.softAP("BasicEngine-OTA", "basicengine", 6);
  }

  const IPAddress ip = runningAp ? WiFi.softAPIP() : WiFi.localIP();
  MDNS.begin(hostname);
  MDNS.addService("http", "tcp", 80);

  ESP8266WebServer web(80);
  ESP8266HTTPUpdateServer updater;

  web.on("/", HTTP_GET, [&s, &web, runningAp, ip, hostname]() {
    web.send(200, "text/html", buildPortalHtml(s, runningAp, ip, hostname));
  });

  web.on("/sd-rescan", HTTP_POST, [&s, &web, &video, runningAp, ip, hostname]() {
    scanSdFirmwares(s);
    drawLauncherScreen(s, video, runningAp, ip, hostname,
                       "SD RESCANNED - READY", ColGreen);
    web.sendHeader("Location", "/");
    web.send(303, "text/plain", "OK");
  });

  web.on("/sd-flash", HTTP_POST, [&s, &web, &video, runningAp, ip, hostname]() {
    const String path = web.arg("path");
    if (path.length() == 0) {
      web.send(400, "text/plain", "Missing path");
      return;
    }
    web.send(200, "text/html",
             "<html><body style='background:#0b0f17;color:#f1f5f9;font-family:sans-serif;padding:24px'>"
             "<h2>Flashing from MicroSD...</h2><p>Watch TV progress bar.</p></body></html>");
    delay(200);
    if (!flashFromSd(s, video, path.c_str())) {
      drawLauncherScreen(s, video, runningAp, ip, hostname,
                         "SD FLASH FAILED!", ColRed);
    }
  });

  web.on(
      "/upload", HTTP_POST,
      [&s, &web, &video, runningAp, ip, hostname]() {
        if (s.uploadOtaOk) {
          web.send(200, "text/html",
                   "<html><body style='background:#0b0f17;color:#f1f5f9;font-family:sans-serif;padding:24px'>"
                   "<h2>Firmware Updated! Rebooting...</h2></body></html>");
          delay(400);
          ESP.restart();
        } else {
          drawLauncherScreen(s, video, runningAp, ip, hostname,
                             "WEB OTA FAILED!", ColRed);
          web.send(500, "text/plain", "OTA update failed");
        }
      },
      [&s, &web, &video]() {
        HTTPUpload& upload = web.upload();
        if (upload.status == UPLOAD_FILE_START) {
          s.uploadOtaOk = false;
          s.uploadSdOpen = false;
          s.uploadBytes = 0;
          s.uploadSaveToSd = web.hasArg("save_sd");
          const uint32_t maxSpace = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
          Update.begin(maxSpace);

          if (s.uploadSaveToSd && SpiBus::acquireSdBus()) {
            if (mountSdInternal(s)) {
              if (!s.sd.exists("/fw")) {
                s.sd.mkdir("/fw");
              }
              char cleanName[36];
              sanitizeFilename(upload.filename.c_str(), cleanName,
                               sizeof(cleanName));
              snprintf(s.uploadSdPath, sizeof(s.uploadSdPath), "/fw/%s", cleanName);
              s.uploadSdFile = s.sd.open(s.uploadSdPath, O_WRONLY | O_CREAT | O_TRUNC);
              s.uploadSdOpen = static_cast<bool>(s.uploadSdFile);
            }
            SpiBus::releaseSdBus();
          }
          drawOtaProgress(video, "WEB OTA:", 0, 100);
        } else if (upload.status == UPLOAD_FILE_WRITE) {
          if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
            Update.printError(Serial);
          }
          if (s.uploadSdOpen && SpiBus::acquireSdBus()) {
            s.uploadSdFile.write(upload.buf, upload.currentSize);
            SpiBus::releaseSdBus();
          }
          s.uploadBytes += upload.currentSize;
        } else if (upload.status == UPLOAD_FILE_END) {
          if (s.uploadSdOpen && SpiBus::acquireSdBus()) {
            s.uploadSdFile.flush();
            s.uploadSdFile.close();
            SpiBus::releaseSdBus();
            Serial.printf("[OTA_SD] Saved copy to %s (%lu B)\n",
                          s.uploadSdPath, static_cast<unsigned long>(s.uploadBytes));
          }
          s.uploadSdOpen = false;
          s.uploadOtaOk = Update.end(true);
          if (s.uploadOtaOk) {
            drawOtaProgress(video, "WEB OTA:", 100, 100);
          }
        } else if (upload.status == UPLOAD_FILE_ABORTED) {
          if (s.uploadSdOpen && SpiBus::acquireSdBus()) {
            s.uploadSdFile.close();
            SpiBus::releaseSdBus();
          }
          s.uploadSdOpen = false;
          Update.end();
        }
      });

  updater.setup(&web, "/update");
  web.begin();

  ArduinoOTA.setHostname(hostname);
  ArduinoOTA.onStart([&video]() {
    Serial.println(F("[OTA] ArduinoOTA upload start"));
    drawOtaProgress(video, "WI-FI OTA:", 0, 100);
  });
  ArduinoOTA.onProgress([&video](unsigned int progress, unsigned int total) {
    static uint8_t lastBucket = 255;
    const uint8_t pct = total ? static_cast<uint8_t>((progress * 100UL) / total) : 0;
    const uint8_t bucket = static_cast<uint8_t>(pct / 10);
    if (bucket != lastBucket || pct == 100) {
      lastBucket = bucket;
      drawOtaProgress(video, "WI-FI OTA:", progress, total);
    }
  });
  ArduinoOTA.onEnd([&video]() {
    Serial.println(F("[OTA] complete; rebooting"));
    video.fillRect(4, 152, 248, 24, ColBlack);
    drawText(6, 156, "DONE! REBOOTING...", ColGreen, ColBlack);
    video.swapBuffers();
  });
  ArduinoOTA.onError([&video](ota_error_t err) {
    Serial.printf("[OTA] error=%u\n", static_cast<unsigned>(err));
    drawText(6, 156, "OTA ERROR! RETRY", ColRed, ColBlack);
    video.swapBuffers();
  });
  ArduinoOTA.begin();

  drawLauncherScreen(s, video, runningAp, ip, hostname,
                     "READY FOR OTA / SD FLASH", ColGreen);
  Serial.printf("[OTA] Ready ip=%s url=http://%s/ mdns=%s.local sd_bins=%u heap=%lu\n",
                ip.toString().c_str(), ip.toString().c_str(), hostname,
                static_cast<unsigned>(s.entryCount),
                static_cast<unsigned long>(ESP.getFreeHeap()));

  while (true) {
    ArduinoOTA.handle();
    web.handleClient();
    MDNS.update();

    Ps2KeyEvent ev;
    if (keyboard.readKey(ev) && ev.pressed && !ev.extended) {
      if (ev.scancode == 0x76) { // ESC
        Serial.println(F("[OTA] cancelled by user; rebooting"));
        delay(150);
        ESP.restart();
      } else if (ev.ascii == 'r' || ev.ascii == 'R') {
        scanSdFirmwares(s);
        drawLauncherScreen(s, video, runningAp, ip, hostname,
                           "SD RESCANNED - READY", ColGreen);
      } else if (ev.ascii >= '1' && ev.ascii <= '9') {
        const uint8_t idx = static_cast<uint8_t>(ev.ascii - '1');
        if (idx < s.entryCount) {
          if (!flashFromSd(s, video, s.entries[idx].fullPath)) {
            drawLauncherScreen(s, video, runningAp, ip, hostname,
                               "SD FLASH FAILED!", ColRed);
          }
        }
      }
    }
    yield();
  }
}
