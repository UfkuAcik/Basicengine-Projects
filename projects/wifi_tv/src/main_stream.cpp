#define STREAM_ENABLE_I2S 1

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <EEPROM.h>
#include <ESP8266HTTPUpdateServer.h>
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <WiFiUdp.h>
#include <stdio.h>
#include <string.h>
#include <user_interface.h>

#include "hal/i2s_audio_hal.h"
#include "hal/ota_hal.h"
#include "hal/ps2_hal.h"
#include "hal/psx_hal.h"
#include "hal/tiny_font.h"
#include "hal/vs23s010_hal.h"
#include "wifi_config.h"

Vs23s010Hal video;

#ifndef WIFI_HOSTNAME
#define WIFI_HOSTNAME "basicengine"
#endif

#ifndef TELEMETRY_UDP_PORT
#define TELEMETRY_UDP_PORT 5002
#endif

namespace {
constexpr uint8_t VideoPacketType = 0x04;
constexpr uint8_t ControlPacketType = 0x05;
constexpr uint8_t AudioPacketType = 0x02;

constexpr uint8_t VideoFlagFrameEnd = 0x01;
constexpr uint8_t VideoFlagSingleBuffer = 0x02;

constexpr uint8_t CtrlHud = 0x01;
constexpr uint8_t CtrlPattern = 0x02;
constexpr uint8_t CtrlSpiMhz = 0x03;
constexpr uint8_t CtrlPalMode = 0x04;
constexpr uint8_t CtrlTelemPort = 0x05;
constexpr uint8_t CtrlResetScreen = 0x06;

constexpr uint16_t AudioUdpPort = 5001;
constexpr uint16_t AudioPacketSamples = 256;
constexpr uint16_t AudioPacketHeaderBytes = 4;
constexpr uint16_t AudioUdpPacketBytes =
    AudioPacketHeaderBytes + AudioPacketSamples;
constexpr uint16_t AudioQueueCapacity = 4096;
constexpr uint16_t AudioPrebufferBytes = 1024;

constexpr uint16_t TcpReadChunkBytes = 1024;
constexpr uint16_t MaxRleRowBytes = 320;
constexpr uint8_t BatchRows = 8;
constexpr uint32_t TcpReadTimeoutMs = 4000UL;
constexpr uint32_t TcpIdleTimeoutMs = 8000UL;

constexpr uint16_t EepromSize = 256;
constexpr uint32_t ConfigMagic = 0xBE202602UL;
constexpr uint32_t StaConnectTimeoutMs = 12000UL;
constexpr uint32_t TelemetryIntervalMs = 500UL;
constexpr uint32_t InputPollIntervalMs = 33UL;

constexpr uint8_t ColorBlack = 0x00;
constexpr uint8_t ColorWhite = 0xFF;
constexpr uint8_t ColorCyan = 0x1D;
constexpr uint8_t ColorGreen = 0x9C;
constexpr uint8_t ColorYellow = 0x87;
constexpr uint8_t ColorBlue = 0x78;
constexpr uint8_t ColorRed = 0xE2;

struct ReceiverConfig {
  uint32_t magic;
  uint8_t useAp;
  uint8_t palMode;
  uint8_t spiMhz;
  uint8_t hudEnabled;
  char ssid[33];
  char pass[65];
  uint32_t crc32;
};

const char WebIndexHtml[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>BASIC Engine Wi-Fi TV</title>
<style>
body{margin:0;background:#0b0f17;color:#f1f5f9;font-family:system-ui,-apple-system,Segoe UI,sans-serif;padding:20px}
.wrap{max-width:560px;margin:0 auto}
.card{background:#121824;border:1px solid #1f293b;border-radius:12px;padding:18px;margin-bottom:14px}
h1{font-size:20px;margin:0 0 4px}
.sub{color:#94a3b8;font-size:12px;margin:0 0 14px}
h2{font-size:13px;color:#93c5fd;text-transform:uppercase;letter-spacing:.06em;margin:0 0 12px}
label{display:block;font-size:12px;color:#cbd5e1;margin:8px 0 4px}
input,select{width:100%;box-sizing:border-box;background:#0d121b;color:#f1f5f9;border:1px solid #2d3a52;border-radius:8px;padding:9px 10px;font-size:14px}
.row{display:flex;gap:8px;flex-wrap:wrap}
button{background:#3b82f6;color:#fff;border:0;border-radius:8px;padding:9px 14px;font-size:13px;font-weight:600;cursor:pointer}
button.alt{background:#1e293b;color:#e2e8f0}
button.warn{background:#7f1d1d;color:#fecaca}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:8px;font-size:13px}
.kv{background:#0d121b;border:1px solid #1f293b;border-radius:8px;padding:8px 10px}
.k{color:#64748b;font-size:10px;text-transform:uppercase}
.v{font-family:ui-monospace,Consolas,monospace;font-size:14px;margin-top:2px}
</style>
</head>
<body>
<div class="wrap">
  <h1>BASIC Engine Wi-Fi TV</h1>
  <p class="sub">ESP-12F Rev.2 Receiver v1.0 &middot; mDNS: basicengine.local</p>
  <div class="card">
    <h2>Live Status</h2>
    <div class="grid" id="st">
      <div class="kv"><div class="k">IP / Mode</div><div class="v" id="s_ip">--</div></div>
      <div class="kv"><div class="k">FPS / KB/s</div><div class="v" id="s_fps">--</div></div>
      <div class="kv"><div class="k">RSSI / Heap</div><div class="v" id="s_sys">--</div></div>
      <div class="kv"><div class="k">SPI / Video</div><div class="v" id="s_vid">--</div></div>
    </div>
  </div>
  <div class="card">
    <h2>Quick Controls</h2>
    <div class="row">
      <button type="button" onclick="ctrl('hud',1)">HUD On</button>
      <button type="button" class="alt" onclick="ctrl('hud',0)">HUD Off</button>
      <button type="button" class="alt" onclick="ctrl('pattern',0)">Ready</button>
      <button type="button" class="alt" onclick="ctrl('pattern',1)">Bars</button>
      <button type="button" class="alt" onclick="ctrl('pattern',2)">Grid</button>
    </div>
    <div class="row" style="margin-top:10px">
      <button type="button" class="alt" onclick="ctrl('spi',11)">11 MHz</button>
      <button type="button" class="alt" onclick="ctrl('spi',14)">14 MHz</button>
      <button type="button" class="alt" onclick="ctrl('spi',18)">18 MHz</button>
    </div>
  </div>
  <div class="card">
    <h2>Receiver Configuration</h2>
    <form method="post" action="/save">
      <label>Wi-Fi Mode</label>
      <select name="use_ap" id="f_ap">
        <option value="0">Station (Join Router, AP Fallback)</option>
        <option value="1">Access Point (BasicEngine-TV @ 192.168.4.1)</option>
      </select>
      <label>Router SSID</label>
      <input name="ssid" id="f_ssid" maxlength="32" placeholder="Your Wi-Fi SSID">
      <label>Router Password</label>
      <input name="pass" type="password" maxlength="64" placeholder="Leave blank to keep saved password">
      <div class="row">
        <div style="flex:1">
          <label>Video Standard</label>
          <select name="pal" id="f_pal">
            <option value="0">NTSC (3.579545 MHz)</option>
            <option value="1">PAL (4.433619 MHz)</option>
          </select>
        </div>
        <div style="flex:1">
          <label>VS23 SPI Clock</label>
          <select name="spi" id="f_spi">
            <option value="11">11 MHz (safe)</option>
            <option value="14">14 MHz (solid)</option>
            <option value="18">18 MHz (marginal)</option>
          </select>
        </div>
      </div>
      <label><input type="checkbox" name="hud" id="f_hud" value="1" style="width:auto;margin-right:6px">Enable TV HUD overlay at boot</label>
      <div class="row" style="margin-top:14px">
        <button type="submit">Save &amp; Reboot</button>
        <a href="/update" style="display:inline-flex;align-items:center;background:#1e293b;color:#93c5fd;text-decoration:none;border-radius:8px;padding:9px 14px;font-size:13px;font-weight:600">Firmware OTA (/update)</a>
        <button type="button" class="warn" onclick="resetCfg()">Factory Defaults</button>
      </div>
    </form>
  </div>
</div>
<script>
async function refresh(){
  try{
    const r=await fetch('/api/status');const j=await r.json();
    document.getElementById('s_ip').textContent=j.ip+' ('+(j.ap?'AP':'STA')+')';
    document.getElementById('s_fps').textContent=(j.fps/10).toFixed(1)+' / '+j.t_kbps;
    document.getElementById('s_sys').textContent=j.rssi+'dBm / '+Math.round(j.heap/1024)+'K';
    document.getElementById('s_vid').textContent=j.spi_mhz+'MHz '+(j.pal?'PAL':'NTSC');
  }catch(e){}
}
async function loadForm(){
  try{
    const r=await fetch('/api/status');const j=await r.json();
    document.getElementById('f_ap').value=j.ap_cfg?'1':'0';
    document.getElementById('f_ssid').value=j.ssid||'';
    document.getElementById('f_pal').value=j.pal?'1':'0';
    document.getElementById('f_spi').value=String(j.spi_mhz);
    document.getElementById('f_hud').checked=!!j.hud;
  }catch(e){}
}
async function ctrl(k,v){
  await fetch('/control',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:k+'='+encodeURIComponent(v)});
  setTimeout(refresh,150);
}
async function resetCfg(){
  if(!confirm('Reset saved EEPROM config and reboot?'))return;
  await fetch('/reset-cfg',{method:'POST'});
}
loadForm();refresh();setInterval(refresh,1500);
</script>
</body>
</html>)HTML";

I2sAudioHal audio;
Ps2Hal keyboard;
PsxHal psx;
WiFiServer streamServer(STREAM_PORT);
WiFiClient streamClient;
WiFiUDP audioUdp;
WiFiUDP telemUdp;
ESP8266WebServer webServer(80);
ESP8266HTTPUpdateServer httpUpdater;

alignas(4) uint8_t rowBatchBuf[BatchRows * Vs23s010Hal::Width];
uint8_t rleRowBuf[MaxRleRowBytes];
uint8_t tcpBuf[TcpReadChunkBytes];
uint16_t tcpBufPos = 0;
uint16_t tcpBufLen = 0;

uint8_t audioUdpPacket[AudioUdpPacketBytes];
uint8_t audioQueue[AudioQueueCapacity];

ReceiverConfig cfg;
bool runningAp = false;
bool audioReady = false;
bool audioPlaybackStarted = false;
bool hasAudioSeq = false;
uint8_t lastAudioSeq = 0;
uint8_t lastAudioSample = 128;
bool psxReady = false;
bool psxConnected = false;
uint16_t lastPsxButtons = 0;

bool frameActive = false;
uint8_t activeFrameId = 0;
uint8_t activePattern = 0;
uint32_t lastTcpPacketAt = 0;
char lastDiscReason[40] = "none";

void setDiscReason(const char* reason) {
  strncpy(lastDiscReason, reason, sizeof(lastDiscReason) - 1);
  lastDiscReason[sizeof(lastDiscReason) - 1] = '\0';
}

uint32_t receivedBytes = 0;
uint32_t compressedVideoBytes = 0;
uint32_t tcpReadTimeUs = 0;
uint32_t tcpReadCount = 0;
uint32_t spiWriteTimeUs = 0;
uint32_t spiWriteCount = 0;
uint32_t swapTimeUs = 0;
uint32_t swapCount = 0;
uint32_t completedFrames = 0;
uint32_t audioDroppedPackets = 0;
uint32_t audioSeqGaps = 0;
uint32_t statsStartedAt = 0;
uint32_t lastInputPollAt = 0;

uint16_t audioQueueRead = 0;
uint16_t audioQueueWrite = 0;
uint16_t audioQueueSize = 0;

// Cached metrics for TV HUD and HTTP /api/status
uint32_t lastFpsTenths = 0;
uint32_t lastVideoKbps = 0;
uint32_t lastTotalKbps = 0;
uint32_t lastReadUs = 0;
uint32_t lastSpiUs = 0;
uint32_t lastSwapUs = 0;
uint32_t lastAudioDrops = 0;
uint32_t lastAudioGaps = 0;

// Telemetry UDP peer (registered via BE_SUB or control packet 0x05)
IPAddress telemPeerIp;
uint16_t telemPeerPort = 0;
bool telemPeerValid = false;

bool isPlaceholder(const char* value) {
  return !value || value[0] == '\0' || strncmp(value, "YOUR_", 5) == 0;
}

uint32_t computeCrc32(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xEDB88320UL & (0U - (crc & 1U)));
    }
  }
  return crc ^ 0xFFFFFFFFUL;
}

uint8_t sanitizeSpiMhz(uint8_t mhz) {
  if (mhz == 11 || mhz == 14 || mhz == 18) {
    return mhz;
  }
  return 14;
}

void seedDefaultConfig(ReceiverConfig& out) {
  memset(&out, 0, sizeof(out));
  out.magic = ConfigMagic;
  out.useAp = (WIFI_USE_AP != 0) ? 1 : 0;
  out.palMode = 0;
  out.spiMhz = sanitizeSpiMhz(static_cast<uint8_t>(STREAM_SPI_HZ / 1000000UL));
  out.hudEnabled = 0;
  if (!isPlaceholder(WIFI_SSID)) {
    strncpy(out.ssid, WIFI_SSID, sizeof(out.ssid) - 1);
  }
  if (!isPlaceholder(WIFI_PASS)) {
    strncpy(out.pass, WIFI_PASS, sizeof(out.pass) - 1);
  }
  out.crc32 = computeCrc32(reinterpret_cast<const uint8_t*>(&out),
                           offsetof(ReceiverConfig, crc32));
}

bool loadConfig() {
  EEPROM.begin(EepromSize);
  EEPROM.get(0, cfg);
  const uint32_t expected = computeCrc32(
      reinterpret_cast<const uint8_t*>(&cfg), offsetof(ReceiverConfig, crc32));
  if (cfg.magic != ConfigMagic || cfg.crc32 != expected) {
    seedDefaultConfig(cfg);
    return false;
  }
  cfg.ssid[sizeof(cfg.ssid) - 1] = '\0';
  cfg.pass[sizeof(cfg.pass) - 1] = '\0';
  cfg.spiMhz = sanitizeSpiMhz(cfg.spiMhz);
  cfg.useAp = cfg.useAp ? 1 : 0;
  cfg.palMode = cfg.palMode ? 1 : 0;
  cfg.hudEnabled = cfg.hudEnabled ? 1 : 0;
  return true;
}

void saveConfig() {
  cfg.magic = ConfigMagic;
  cfg.spiMhz = sanitizeSpiMhz(cfg.spiMhz);
  cfg.crc32 = computeCrc32(reinterpret_cast<const uint8_t*>(&cfg),
                           offsetof(ReceiverConfig, crc32));
  EEPROM.put(0, cfg);
  EEPROM.commit();
}

void clearConfig() {
  ReceiverConfig blank;
  memset(&blank, 0xFF, sizeof(blank));
  EEPROM.put(0, blank);
  EEPROM.commit();
}

IPAddress activeIp() {
  return runningAp ? WiFi.softAPIP() : WiFi.localIP();
}

void showReadyScreen() {
  const IPAddress ip = activeIp();
  video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
  video.fillRect(0, 0, Vs23s010Hal::Width, 14, ColorBlue);
  drawText(6, 3, "BASIC ENGINE WI-FI TV V1.0", ColorWhite, ColorBlue);

  char line[42];
  snprintf(line, sizeof(line), "%s %u.%u.%u.%u:%u",
           runningAp ? "AP " : "STA",
           static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
           static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]),
           static_cast<unsigned>(STREAM_PORT));
  drawText(6, 26, line, ColorGreen, ColorBlack);

  snprintf(line, sizeof(line), "MDNS: %s.LOCAL", WIFI_HOSTNAME);
  drawText(6, 42, line, ColorCyan, ColorBlack);

  snprintf(line, sizeof(line), "WEB: HTTP://%u.%u.%u.%u/",
           static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
           static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]));
  drawText(6, 58, line, ColorWhite, ColorBlack);

  snprintf(line, sizeof(line), "SPI:%uMHZ %s HUD:%s",
           static_cast<unsigned>(cfg.spiMhz),
           cfg.palMode ? "PAL" : "NTSC",
           cfg.hudEnabled ? "ON" : "OFF");
  drawText(6, 78, line, ColorYellow, ColorBlack);

  if (runningAp) {
    snprintf(line, sizeof(line), "SSID: %s",
             isPlaceholder(WIFI_AP_SSID) ? "BasicEngine-TV" : WIFI_AP_SSID);
    drawText(6, 98, line, ColorCyan, ColorBlack);
  }

  snprintf(line, sizeof(line), "HEAP:%uB I2S:%s PSX:%s",
           static_cast<unsigned>(ESP.getFreeHeap()),
           audioReady ? "OK" : "NO",
           psxConnected ? "OK" : "--");
  drawText(6, 120, line, ColorWhite, ColorBlack);

  drawText(6, 150, "H:HUD  G:PATTERN", ColorYellow, ColorBlack);
  drawText(6, 166, "UDP:5001 AUD  5002 TEL", ColorCyan, ColorBlack);
  video.swapBuffers();
}

void applyPattern(uint8_t pattern) {
  activePattern = pattern;
  if (pattern == 1) {
    video.drawColorBars();
    video.swapBuffers();
  } else if (pattern == 2) {
    video.drawCalibrationGrid();
    video.swapBuffers();
  } else {
    activePattern = 0;
    showReadyScreen();
  }
}

void renderHudOverlayToBackBuffer() {
  if (!cfg.hudEnabled) {
    return;
  }
  memset(rowBatchBuf, ColorBlack, 8 * Vs23s010Hal::Width);
  char hud[44];
  snprintf(hud, sizeof(hud), "%2lu.%luF %3luK %ddB %uK",
           static_cast<unsigned long>(lastFpsTenths / 10),
           static_cast<unsigned long>(lastFpsTenths % 10),
           static_cast<unsigned long>(lastTotalKbps),
           runningAp ? 0 : static_cast<int>(WiFi.RSSI()),
           static_cast<unsigned>(ESP.getFreeHeap() / 1024U));
  drawTextToBuffer(rowBatchBuf, Vs23s010Hal::Width, 8, 2, 0, hud,
                   ColorGreen, ColorBlack);
  video.writeScanlineBlock(0, 8, rowBatchBuf);
}

void serviceAudio();

void waitVBlankAndSwap() {
  const uint32_t waitStart = millis();
  while (!video.isInVBlank() && (millis() - waitStart) < 25UL) {
    serviceAudio();
    yield();
  }
  const uint32_t swapStartedAt = micros();
  video.swapBuffersNow();
  swapTimeUs += micros() - swapStartedAt;
  ++swapCount;
}

void publishCurrentFrame() {
  renderHudOverlayToBackBuffer();
  waitVBlankAndSwap();
  ++completedFrames;
}

void queueAudioSamples(const uint8_t* samples, uint16_t count) {
  if (!audioReady || count == 0) {
    return;
  }
  if (count > AudioQueueCapacity - audioQueueSize) {
    ++audioDroppedPackets;
    return;
  }
  for (uint16_t i = 0; i < count; ++i) {
    audioQueue[audioQueueWrite] = samples[i];
    audioQueueWrite = (audioQueueWrite + 1) % AudioQueueCapacity;
  }
  audioQueueSize += count;
  lastAudioSample = samples[count - 1];
}

void concealAudioGap(uint8_t gapPackets) {
  if (!audioReady || audioQueueSize >= 512) {
    return;
  }
  const uint16_t fillCount = static_cast<uint16_t>(gapPackets > 2 ? 2 : gapPackets) * 128U;
  if (fillCount > AudioQueueCapacity - audioQueueSize) {
    return;
  }
  const int16_t delta = 128 - static_cast<int16_t>(lastAudioSample);
  for (uint16_t i = 0; i < fillCount; ++i) {
    const uint8_t s = static_cast<uint8_t>(
        static_cast<int16_t>(lastAudioSample) + (delta * static_cast<int32_t>(i + 1)) / fillCount);
    audioQueue[audioQueueWrite] = s;
    audioQueueWrite = (audioQueueWrite + 1) % AudioQueueCapacity;
  }
  audioQueueSize += fillCount;
  lastAudioSample = 128;
}

void serviceAudioQueue() {
  if (!audioReady || audioQueueSize == 0) {
    return;
  }
  if (!audioPlaybackStarted) {
    if (audioQueueSize < AudioPrebufferBytes) {
      return;
    }
    audioPlaybackStarted = true;
  }
  const uint16_t contiguous =
      audioQueueRead + audioQueueSize <= AudioQueueCapacity
          ? audioQueueSize
          : AudioQueueCapacity - audioQueueRead;
  const size_t sent =
      audio.pushSamples8Bit(audioQueue + audioQueueRead, contiguous);
  audioQueueRead = (audioQueueRead + sent) % AudioQueueCapacity;
  audioQueueSize -= static_cast<uint16_t>(sent);
}

void serviceAudioUdp() {
  int packetSize = audioUdp.parsePacket();
  while (packetSize > 0) {
    if (ESP.getFreeHeap() < 9000U) {
      ++audioDroppedPackets;
      while (audioUdp.available() > 0) {
        audioUdp.read();
      }
      packetSize = audioUdp.parsePacket();
      continue;
    }
    if (packetSize <= AudioUdpPacketBytes) {
      const int bytesRead = audioUdp.read(audioUdpPacket, packetSize);
      if (bytesRead == packetSize && packetSize >= AudioPacketHeaderBytes) {
        const uint8_t seq = audioUdpPacket[1];
        const uint16_t sampleCount =
            static_cast<uint16_t>(audioUdpPacket[2]) |
            (static_cast<uint16_t>(audioUdpPacket[3]) << 8);
        if (audioUdpPacket[0] == AudioPacketType &&
            sampleCount <= AudioPacketSamples &&
            packetSize == AudioPacketHeaderBytes + sampleCount) {
          receivedBytes += static_cast<uint32_t>(packetSize);
          if (hasAudioSeq) {
            const uint8_t gap = static_cast<uint8_t>(seq - lastAudioSeq - 1);
            if (gap >= 1 && gap <= 3) {
              audioSeqGaps += gap;
              concealAudioGap(gap);
            }
          }
          lastAudioSeq = seq;
          hasAudioSeq = true;
          queueAudioSamples(audioUdpPacket + AudioPacketHeaderBytes,
                            sampleCount);
        }
      }
    } else {
      while (audioUdp.available() > 0) {
        audioUdp.read();
      }
    }
    packetSize = audioUdp.parsePacket();
  }
}

void serviceAudio() {
  serviceAudioUdp();
  serviceAudioQueue();
}

void resetTcpReader() {
  tcpBufPos = 0;
  tcpBufLen = 0;
}

void abortStreamClient(WiFiClient& client, const char* reason) {
  if (reason != nullptr) {
    setDiscReason(reason);
  }
  client.stop();
  resetTcpReader();
  frameActive = false;
}

bool readExactBuffered(WiFiClient& client, uint8_t* destination, size_t length) {
  size_t got = 0;
  uint32_t lastProgressMs = millis();
  while (got < length) {
    if (tcpBufPos < tcpBufLen) {
      const size_t avail = static_cast<size_t>(tcpBufLen - tcpBufPos);
      const size_t need = length - got;
      const size_t copyLen = avail < need ? avail : need;
      memcpy(destination + got, tcpBuf + tcpBufPos, copyLen);
      tcpBufPos += static_cast<uint16_t>(copyLen);
      got += copyLen;
      lastProgressMs = millis();
      continue;
    }

    serviceAudio();
    const int n = client.read(tcpBuf, TcpReadChunkBytes);
    if (n > 0) {
      tcpBufPos = 0;
      tcpBufLen = static_cast<uint16_t>(n);
      lastProgressMs = millis();
    } else if (!client.connected()) {
      return false;
    } else if (millis() - lastProgressMs > TcpReadTimeoutMs) {
      Serial.println(F("[STREAM] TCP read timeout; disconnecting"));
      abortStreamClient(client, "read_timeout");
      return false;
    } else {
      yield();
    }
  }
  return true;
}

bool IRAM_ATTR decodeRleRowFromBuf(const uint8_t* src, uint16_t rleLen,
                                    uint8_t* dst) {
  uint16_t srcPos = 0;
  uint16_t dstPos = 0;
  while (srcPos < rleLen) {
    const uint8_t control = src[srcPos++];
    if (control < 128) {
      const uint16_t litLen = static_cast<uint16_t>(control) + 1;
      if (srcPos + litLen > rleLen || dstPos + litLen > Vs23s010Hal::Width) {
        return false;
      }
      for (uint16_t i = 0; i < litLen; ++i) {
        dst[dstPos++] = src[srcPos++];
      }
    } else {
      const uint16_t runLen = static_cast<uint16_t>(control) - 126;
      if (srcPos >= rleLen || dstPos + runLen > Vs23s010Hal::Width) {
        return false;
      }
      const uint8_t pixel = src[srcPos++];
      for (uint16_t i = 0; i < runLen; ++i) {
        dst[dstPos++] = pixel;
      }
    }
  }
  return dstPos == Vs23s010Hal::Width;
}

bool flushRowBatch(uint16_t& batchStart, uint8_t& batchCount) {
  if (batchCount == 0) {
    return true;
  }
  const uint32_t spiStartedAt = micros();
  const bool ok = video.writeScanlineBlock(batchStart, batchCount, rowBatchBuf);
  spiWriteTimeUs += micros() - spiStartedAt;
  ++spiWriteCount;
  batchCount = 0;
  return ok;
}

bool decodeCompressedFrame(WiFiClient& client, uint8_t frameId, uint8_t flags,
                           uint16_t payloadLength) {
  const bool singleBuffer = (flags & VideoFlagSingleBuffer) != 0;
  uint16_t remaining = payloadLength;
  uint16_t batchStart = 0;
  uint8_t batchCount = 0;
  uint8_t legacyYieldCounter = 0;

  while (remaining > 0) {
    if (remaining < 3) {
      Serial.println(F("[VIDEO] incomplete row record; disconnecting"));
      abortStreamClient(client, "short_row");
      return false;
    }

    uint8_t rowHeader[3];
    if (!readExactBuffered(client, rowHeader, sizeof(rowHeader))) {
      Serial.println(F("[STREAM] connection closed during row header"));
      return false;
    }
    remaining -= sizeof(rowHeader);
    const uint8_t rowY = rowHeader[0];
    const uint16_t rleLength =
        static_cast<uint16_t>(rowHeader[1]) |
        (static_cast<uint16_t>(rowHeader[2]) << 8);
    if (rowY >= Vs23s010Hal::Height || rleLength == 0 ||
        rleLength > remaining || rleLength > MaxRleRowBytes) {
      Serial.println(F("[VIDEO] invalid row record; disconnecting"));
      abortStreamClient(client, "bad_row");
      return false;
    }

    if (!readExactBuffered(client, rleRowBuf, rleLength)) {
      Serial.println(F("[STREAM] connection closed during RLE data"));
      return false;
    }
    remaining -= rleLength;

    if (singleBuffer) {
      if (batchCount > 0 &&
          (rowY != batchStart + batchCount || batchCount >= BatchRows)) {
        if (!flushRowBatch(batchStart, batchCount)) {
          abortStreamClient(client, "spi_err");
          return false;
        }
        serviceAudio();
        yield();
      }
      if (batchCount == 0) {
        batchStart = rowY;
      }
      uint8_t* dst = rowBatchBuf + static_cast<uint16_t>(batchCount) * Vs23s010Hal::Width;
      if (!decodeRleRowFromBuf(rleRowBuf, rleLength, dst)) {
        Serial.println(F("[VIDEO] RLE decode error; disconnecting"));
        abortStreamClient(client, "rle_err");
        return false;
      }
      ++batchCount;
    } else {
      if (!decodeRleRowFromBuf(rleRowBuf, rleLength, rowBatchBuf)) {
        Serial.println(F("[VIDEO] RLE decode error; disconnecting"));
        abortStreamClient(client, "rle_err");
        return false;
      }
      const uint32_t spiStartedAt = micros();
      const bool ok =
          video.writeScanlineBoth(rowY, rowBatchBuf, Vs23s010Hal::Width);
      spiWriteTimeUs += micros() - spiStartedAt;
      ++spiWriteCount;
      if (!ok) {
        abortStreamClient(client, "spi_err");
        return false;
      }
      if (++legacyYieldCounter >= BatchRows) {
        legacyYieldCounter = 0;
        serviceAudio();
        yield();
      }
    }
    serviceAudio();
  }

  if (singleBuffer && !flushRowBatch(batchStart, batchCount)) {
    abortStreamClient(client, "spi_err");
    return false;
  }

  receivedBytes += static_cast<uint32_t>(payloadLength) + 5;
  compressedVideoBytes += static_cast<uint32_t>(payloadLength) + 5;
  activeFrameId = frameId;
  frameActive = true;
  if ((flags & VideoFlagFrameEnd) != 0) {
    publishCurrentFrame();
    frameActive = false;
  }
  return true;
}

bool handleControlCommand(uint8_t cmd, uint16_t arg, WiFiClient& client) {
  switch (cmd) {
  case CtrlHud:
    cfg.hudEnabled = (arg & 0xFF) ? 1 : 0;
    Serial.printf("[CTRL] HUD=%u\n", static_cast<unsigned>(cfg.hudEnabled));
    break;
  case CtrlPattern:
    applyPattern(static_cast<uint8_t>(arg & 0xFF));
    Serial.printf("[CTRL] PATTERN=%u\n", static_cast<unsigned>(activePattern));
    break;
  case CtrlSpiMhz: {
    const uint8_t mhz = sanitizeSpiMhz(static_cast<uint8_t>(arg & 0xFF));
    cfg.spiMhz = mhz;
    video.setSpiClockHz(static_cast<uint32_t>(mhz) * 1000000UL);
    Serial.printf("[CTRL] SPI=%uMHz\n", static_cast<unsigned>(mhz));
    break;
  }
  case CtrlPalMode: {
    const uint8_t pal = (arg & 0xFF) ? 1 : 0;
    if (pal != cfg.palMode) {
      cfg.palMode = pal;
      video.begin(pal != 0);
      video.setSpiClockHz(static_cast<uint32_t>(cfg.spiMhz) * 1000000UL);
      showReadyScreen();
      Serial.printf("[CTRL] VIDEO=%s\n", pal ? "PAL" : "NTSC");
    }
    break;
  }
  case CtrlTelemPort:
    if (arg > 0) {
      telemPeerIp = client.remoteIP();
      telemPeerPort = arg;
      telemPeerValid = true;
      Serial.printf("[CTRL] TELEM peer=%s:%u\n",
                    telemPeerIp.toString().c_str(),
                    static_cast<unsigned>(telemPeerPort));
    }
    break;
  case CtrlResetScreen:
    frameActive = false;
    showReadyScreen();
    break;
  default:
    Serial.printf("[CTRL] unknown cmd=0x%02X\n", static_cast<unsigned>(cmd));
    break;
  }
  return true;
}

bool receiveTcpPacket(WiFiClient& client) {
  if (tcpBufPos >= tcpBufLen && client.available() <= 0) {
    return false;
  }

  const uint32_t packetReadStartedAt = micros();
  uint8_t packetType = 0;
  if (!readExactBuffered(client, &packetType, 1)) {
    return false;
  }

  if (packetType == VideoPacketType) {
    uint8_t header[4];
    if (!readExactBuffered(client, header, sizeof(header))) {
      return false;
    }
    const uint16_t payloadLength =
        static_cast<uint16_t>(header[2]) |
        (static_cast<uint16_t>(header[3]) << 8);
    const bool ok =
        decodeCompressedFrame(client, header[0], header[1], payloadLength);
    tcpReadTimeUs += micros() - packetReadStartedAt;
    ++tcpReadCount;
    return ok;
  }

  if (packetType == ControlPacketType) {
    uint8_t ctrl[3];
    if (!readExactBuffered(client, ctrl, sizeof(ctrl))) {
      return false;
    }
    const uint16_t arg =
        static_cast<uint16_t>(ctrl[1]) | (static_cast<uint16_t>(ctrl[2]) << 8);
    return handleControlCommand(ctrl[0], arg, client);
  }

  Serial.printf("[STREAM] unknown packet type=0x%02X; disconnecting\n",
                static_cast<unsigned>(packetType));
  char reason[24];
  snprintf(reason, sizeof(reason), "unk_0x%02X",
           static_cast<unsigned>(packetType));
  abortStreamClient(client, reason);
  return false;
}

void sendTelemetryPacket() {
  if (!telemPeerValid || telemPeerPort == 0) {
    return;
  }
  char msg[240];
  const int len = snprintf(
      msg, sizeof(msg),
      "{\"type\":\"telem\",\"fps\":%lu,\"v_kbps\":%lu,\"t_kbps\":%lu,"
      "\"read_us\":%lu,\"spi_us\":%lu,\"swap_us\":%lu,\"adrop\":%lu,"
      "\"agap\":%lu,\"rssi\":%d,\"phy\":%u,\"heap\":%u,\"frag\":%u,"
      "\"spi_mhz\":%u,\"pal\":%u,\"hud\":%u}",
      static_cast<unsigned long>(lastFpsTenths),
      static_cast<unsigned long>(lastVideoKbps),
      static_cast<unsigned long>(lastTotalKbps),
      static_cast<unsigned long>(lastReadUs),
      static_cast<unsigned long>(lastSpiUs),
      static_cast<unsigned long>(lastSwapUs),
      static_cast<unsigned long>(lastAudioDrops),
      static_cast<unsigned long>(lastAudioGaps),
      runningAp ? 0 : static_cast<int>(WiFi.RSSI()),
      static_cast<unsigned>(wifi_get_phy_mode()),
      static_cast<unsigned>(ESP.getFreeHeap()),
      static_cast<unsigned>(ESP.getHeapFragmentation()),
      static_cast<unsigned>(cfg.spiMhz),
      static_cast<unsigned>(cfg.palMode),
      static_cast<unsigned>(cfg.hudEnabled));
  if (len > 0 && len < static_cast<int>(sizeof(msg))) {
    telemUdp.beginPacket(telemPeerIp, telemPeerPort);
    telemUdp.write(reinterpret_cast<const uint8_t*>(msg), len);
    telemUdp.endPacket();
  }
}

void sendInputEvent(const char* src, uint8_t sc, char ch, uint16_t btn) {
  if (!telemPeerValid || telemPeerPort == 0) {
    return;
  }
  char msg[96];
  int len = 0;
  if (strcmp(src, "ps2") == 0) {
    const char safeCh = (ch >= 32 && ch <= 126 && ch != '"' && ch != '\\') ? ch : ' ';
    len = snprintf(msg, sizeof(msg),
                   "{\"type\":\"input\",\"src\":\"ps2\",\"sc\":%u,\"ch\":\"%c\",\"down\":1}",
                   static_cast<unsigned>(sc), safeCh);
  } else {
    len = snprintf(msg, sizeof(msg),
                   "{\"type\":\"input\",\"src\":\"psx\",\"btn\":%u}",
                   static_cast<unsigned>(btn));
  }
  if (len > 0 && len < static_cast<int>(sizeof(msg))) {
    telemUdp.beginPacket(telemPeerIp, telemPeerPort);
    telemUdp.write(reinterpret_cast<const uint8_t*>(msg), len);
    telemUdp.endPacket();
  }
}

void serviceTelemetryUdp() {
  int packetSize = telemUdp.parsePacket();
  while (packetSize > 0) {
    char cmd[32];
    const int n = telemUdp.read(reinterpret_cast<uint8_t*>(cmd),
                                packetSize < 31 ? packetSize : 31);
    cmd[n > 0 ? n : 0] = '\0';
    if (strncmp(cmd, "BE_DISCOVER", 11) == 0) {
      const IPAddress ip = activeIp();
      char reply[200];
      const int len = snprintf(
          reply, sizeof(reply),
          "{\"host\":\"%s.local\",\"ip\":\"%u.%u.%u.%u\",\"port\":%u,"
          "\"http\":80,\"spi_mhz\":%u,\"pal\":%u,\"hud\":%u,\"ap\":%u,\"ver\":\"1.0\"}",
          WIFI_HOSTNAME,
          static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
          static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]),
          static_cast<unsigned>(STREAM_PORT),
          static_cast<unsigned>(cfg.spiMhz),
          static_cast<unsigned>(cfg.palMode),
          static_cast<unsigned>(cfg.hudEnabled),
          runningAp ? 1U : 0U);
      if (len > 0) {
        telemUdp.beginPacket(telemUdp.remoteIP(), telemUdp.remotePort());
        telemUdp.write(reinterpret_cast<const uint8_t*>(reply), len);
        telemUdp.endPacket();
      }
    } else if (strncmp(cmd, "BE_SUB", 6) == 0) {
      telemPeerIp = telemUdp.remoteIP();
      telemPeerPort = telemUdp.remotePort();
      telemPeerValid = true;
      sendTelemetryPacket();
    }
    packetSize = telemUdp.parsePacket();
  }
}

void serviceInput() {
  const uint32_t now = millis();
  if (now - lastInputPollAt < InputPollIntervalMs) {
    return;
  }
  lastInputPollAt = now;

  Ps2KeyEvent ev;
  while (keyboard.readKey(ev)) {
    if (!ev.pressed) {
      continue;
    }
    if (!ev.extended && ev.scancode == 0x07) { // F12 = Universal OTA & SD Launcher
      if (streamClient.connected()) {
        streamClient.stop();
      }
      if (audioReady) {
        audio.end();
      }
      OtaHal::runOtaPortal(video, keyboard, WIFI_HOSTNAME);
    }
    if (!streamClient.connected()) {
      const char c = (ev.ascii >= 'a' && ev.ascii <= 'z')
                         ? static_cast<char>(ev.ascii - 32)
                         : ev.ascii;
      if (c == 'H') {
        cfg.hudEnabled = cfg.hudEnabled ? 0 : 1;
        showReadyScreen();
      } else if (c == 'G') {
        applyPattern(static_cast<uint8_t>((activePattern + 1) % 3));
      }
    }
    sendInputEvent("ps2", ev.scancode, ev.ascii, 0);
  }

  if (psxReady && !streamClient.connected()) {
    PsxState st;
    if (psx.poll(st)) {
      psxConnected = st.connected;
      if (st.connected && st.buttons != lastPsxButtons) {
        lastPsxButtons = st.buttons;
        sendInputEvent("psx", 0, 0, st.buttons);
      }
    }
  }
}

void reportStats() {
  const uint32_t now = millis();
  const uint32_t elapsed = now - statsStartedAt;
  if (elapsed < TelemetryIntervalMs) {
    return;
  }

  lastFpsTenths = static_cast<uint32_t>(
      (static_cast<uint64_t>(completedFrames) * 10000ULL) / elapsed);
  lastTotalKbps = static_cast<uint32_t>(
      (static_cast<uint64_t>(receivedBytes) * 1000ULL) / (1024ULL * elapsed));
  lastVideoKbps = static_cast<uint32_t>(
      (static_cast<uint64_t>(compressedVideoBytes) * 1000ULL) /
      (1024ULL * elapsed));
  lastReadUs = tcpReadCount == 0 ? 0 : tcpReadTimeUs / tcpReadCount;
  lastSpiUs = spiWriteCount == 0 ? 0 : spiWriteTimeUs / spiWriteCount;
  lastSwapUs = swapCount == 0 ? 0 : swapTimeUs / swapCount;
  lastAudioDrops = audioDroppedPackets;
  lastAudioGaps = audioSeqGaps;

  if (streamClient.connected() || telemPeerValid) {
    sendTelemetryPacket();
  }

  static uint8_t serialDiv = 0;
  if (++serialDiv >= 4) { // ~2s serial log
    serialDiv = 0;
    Serial.printf(
        "[STREAM] FPS=%lu.%lu v_KB/s=%lu t_KB/s=%lu read_us=%lu spi_us=%lu swap_us=%lu adrop=%lu agap=%lu phy=%u rssi=%d heap=%u frag=%u%%\n",
        static_cast<unsigned long>(lastFpsTenths / 10),
        static_cast<unsigned long>(lastFpsTenths % 10),
        static_cast<unsigned long>(lastVideoKbps),
        static_cast<unsigned long>(lastTotalKbps),
        static_cast<unsigned long>(lastReadUs),
        static_cast<unsigned long>(lastSpiUs),
        static_cast<unsigned long>(lastSwapUs),
        static_cast<unsigned long>(lastAudioDrops),
        static_cast<unsigned long>(lastAudioGaps),
        static_cast<unsigned>(wifi_get_phy_mode()),
        runningAp ? 0 : static_cast<int>(WiFi.RSSI()),
        static_cast<unsigned>(ESP.getFreeHeap()),
        static_cast<unsigned>(ESP.getHeapFragmentation()));
  }

  completedFrames = 0;
  receivedBytes = 0;
  compressedVideoBytes = 0;
  tcpReadTimeUs = 0;
  tcpReadCount = 0;
  spiWriteTimeUs = 0;
  spiWriteCount = 0;
  swapTimeUs = 0;
  swapCount = 0;
  audioDroppedPackets = 0;
  audioSeqGaps = 0;
  statsStartedAt = now;
}

void setupWebServer() {
  webServer.on("/", HTTP_GET, []() {
    webServer.send_P(200, "text/html", WebIndexHtml);
  });

  webServer.on("/api/status", HTTP_GET, []() {
    const IPAddress ip = activeIp();
    char json[420];
    snprintf(
        json, sizeof(json),
        "{\"ip\":\"%u.%u.%u.%u\",\"ap\":%u,\"ap_cfg\":%u,\"ssid\":\"%s\","
        "\"fps\":%lu,\"v_kbps\":%lu,\"t_kbps\":%lu,\"read_us\":%lu,"
        "\"spi_us\":%lu,\"swap_us\":%lu,\"adrop\":%lu,\"agap\":%lu,"
        "\"rssi\":%d,\"heap\":%u,\"frag\":%u,\"spi_mhz\":%u,\"pal\":%u,"
        "\"hud\":%u,\"up\":%lu,\"rst\":\"%s\",\"disc\":\"%s\",\"ver\":\"1.0\"}",
        static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
        static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]),
        runningAp ? 1U : 0U,
        static_cast<unsigned>(cfg.useAp),
        cfg.ssid,
        static_cast<unsigned long>(lastFpsTenths),
        static_cast<unsigned long>(lastVideoKbps),
        static_cast<unsigned long>(lastTotalKbps),
        static_cast<unsigned long>(lastReadUs),
        static_cast<unsigned long>(lastSpiUs),
        static_cast<unsigned long>(lastSwapUs),
        static_cast<unsigned long>(lastAudioDrops),
        static_cast<unsigned long>(lastAudioGaps),
        runningAp ? 0 : static_cast<int>(WiFi.RSSI()),
        static_cast<unsigned>(ESP.getFreeHeap()),
        static_cast<unsigned>(ESP.getHeapFragmentation()),
        static_cast<unsigned>(cfg.spiMhz),
        static_cast<unsigned>(cfg.palMode),
        static_cast<unsigned>(cfg.hudEnabled),
        static_cast<unsigned long>(millis() / 1000UL),
        ESP.getResetReason().c_str(),
        lastDiscReason);
    webServer.send(200, "application/json", json);
  });

  webServer.on("/control", HTTP_POST, []() {
    if (webServer.hasArg("hud")) {
      cfg.hudEnabled = webServer.arg("hud").toInt() ? 1 : 0;
      if (!streamClient.connected()) {
        showReadyScreen();
      }
    }
    if (webServer.hasArg("pattern") && !streamClient.connected()) {
      applyPattern(static_cast<uint8_t>(webServer.arg("pattern").toInt()));
    }
    if (webServer.hasArg("spi")) {
      cfg.spiMhz = sanitizeSpiMhz(static_cast<uint8_t>(webServer.arg("spi").toInt()));
      video.setSpiClockHz(static_cast<uint32_t>(cfg.spiMhz) * 1000000UL);
      if (!streamClient.connected()) {
        showReadyScreen();
      }
    }
    webServer.send(200, "application/json", "{\"ok\":true}");
  });

  webServer.on("/save", HTTP_POST, []() {
    cfg.useAp = webServer.arg("use_ap").toInt() ? 1 : 0;
    const String newSsid = webServer.arg("ssid");
    if (newSsid.length() > 0) {
      strncpy(cfg.ssid, newSsid.c_str(), sizeof(cfg.ssid) - 1);
      cfg.ssid[sizeof(cfg.ssid) - 1] = '\0';
    }
    const String newPass = webServer.arg("pass");
    if (newPass.length() > 0) {
      strncpy(cfg.pass, newPass.c_str(), sizeof(cfg.pass) - 1);
      cfg.pass[sizeof(cfg.pass) - 1] = '\0';
    }
    cfg.palMode = webServer.arg("pal").toInt() ? 1 : 0;
    cfg.spiMhz = sanitizeSpiMhz(static_cast<uint8_t>(webServer.arg("spi").toInt()));
    cfg.hudEnabled = webServer.hasArg("hud") ? 1 : 0;
    saveConfig();
    webServer.send(200, "text/html",
                   "<html><body style='background:#0b0f17;color:#f1f5f9;font-family:sans-serif;padding:24px'>"
                   "<h2>Saved! Rebooting...</h2></body></html>");
    delay(400);
    ESP.restart();
  });

  webServer.on("/reset-cfg", HTTP_POST, []() {
    clearConfig();
    webServer.send(200, "application/json", "{\"ok\":true}");
    delay(400);
    ESP.restart();
  });

  httpUpdater.setup(&webServer, "/update");
  webServer.begin();
  Serial.println(F("[HTTP] Web config portal (:80) & OTA (/update) ready"));
}

void startSoftAp() {
  runningAp = true;
  WiFi.mode(WIFI_AP);
  WiFi.setPhyMode(WIFI_PHY_MODE_11N);
  WiFi.setOutputPower(14.0f);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  wifi_set_sleep_type(NONE_SLEEP_T);
  const IPAddress apIp(192, 168, 4, 1);
  const IPAddress apSubnet(255, 255, 255, 0);
  WiFi.softAPConfig(apIp, apIp, apSubnet);
  const char* apSsid =
      isPlaceholder(WIFI_AP_SSID) ? "BasicEngine-TV" : WIFI_AP_SSID;
  const char* apPass =
      (!isPlaceholder(WIFI_AP_PASS) && strlen(WIFI_AP_PASS) >= 8)
          ? WIFI_AP_PASS
          : "basicengine";
  WiFi.softAP(apSsid, apPass, 6);
  Serial.printf("[WIFI] SoftAP '%s' ready at %s (pass=%s)\n",
                apSsid, WiFi.softAPIP().toString().c_str(), apPass);
}

void setupWiFi() {
  WiFi.hostname(WIFI_HOSTNAME);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  wifi_set_sleep_type(NONE_SLEEP_T);
  WiFi.setPhyMode(WIFI_PHY_MODE_11N);

  if (!cfg.useAp && !isPlaceholder(cfg.ssid)) {
    runningAp = false;
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(cfg.ssid, cfg.pass);
    Serial.printf("[WIFI] connecting to %s\n", cfg.ssid);

    video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
    drawText(6, 20, "CONNECTING TO WI-FI...", ColorYellow, ColorBlack);
    drawText(6, 36, cfg.ssid, ColorCyan, ColorBlack);
    video.swapBuffers();

    const uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED &&
           (millis() - t0 < StaConnectTimeoutMs)) {
      delay(200);
      yield();
    }
    if (WiFi.status() == WL_CONNECTED) {
      WiFi.setSleepMode(WIFI_NONE_SLEEP);
      wifi_set_sleep_type(NONE_SLEEP_T);
      Serial.printf("[WIFI] STA connected ip=%s rssi=%d\n",
                    WiFi.localIP().toString().c_str(),
                    static_cast<int>(WiFi.RSSI()));
      return;
    }
    Serial.println(F("[WIFI] STA timeout; falling back to SoftAP"));
  }

  startSoftAp();
}

void setupOtaAndMdns() {
  if (MDNS.begin(WIFI_HOSTNAME)) {
    MDNS.addService("basicengine", "tcp", STREAM_PORT);
    MDNS.addService("http", "tcp", 80);
    Serial.printf("[MDNS] %s.local ready\n", WIFI_HOSTNAME);
  } else {
    Serial.println(F("[MDNS] failed to start"));
  }

  ArduinoOTA.setHostname(WIFI_HOSTNAME);
  ArduinoOTA.onStart([]() {
    if (streamClient.connected()) {
      streamClient.stop();
    }
    video.fillRect(0, 0, Vs23s010Hal::Width, Vs23s010Hal::Height, ColorBlack);
    drawText(6, 60, "OTA UPDATE IN PROGRESS...", ColorYellow, ColorBlack);
    video.swapBuffers();
    Serial.println(F("[OTA] start"));
  });
  ArduinoOTA.onEnd([]() { Serial.println(F("[OTA] complete")); });
  ArduinoOTA.onError([](ota_error_t err) {
    Serial.printf("[OTA] error=%u\n", static_cast<unsigned>(err));
  });
  ArduinoOTA.begin();
  Serial.println(F("[OTA] ready"));
}
} // namespace

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println(F("[STREAM] BASIC Engine Wi-Fi TV Receiver v1.0 boot"));

  const bool loaded = loadConfig();
  Serial.printf("[CFG] source=%s ap=%u pal=%u spi=%uMHz hud=%u\n",
                loaded ? "EEPROM" : "DEFAULT",
                static_cast<unsigned>(cfg.useAp),
                static_cast<unsigned>(cfg.palMode),
                static_cast<unsigned>(cfg.spiMhz),
                static_cast<unsigned>(cfg.hudEnabled));

  if (!video.begin(cfg.palMode != 0)) {
    Serial.println(F("[VS23] video initialization failed"));
    while (true) {
      yield();
    }
  }
  video.setSpiClockHz(static_cast<uint32_t>(cfg.spiMhz) * 1000000UL);
  Serial.printf("[VS23] DEVID=0x%04X spi=%uMHz %s\n",
                static_cast<unsigned>(video.deviceId()),
                static_cast<unsigned>(cfg.spiMhz),
                cfg.palMode ? "PAL" : "NTSC");

#if STREAM_ENABLE_I2S
  audioReady = audio.begin(8000);
  Serial.println(audioReady ? F("[I2S] 8 kHz ready")
                            : F("[I2S] initialization failed"));
#else
  audioReady = false;
#endif

  keyboard.begin();
  Serial.println(F("[PS2] ready"));

  psxReady = psx.begin(video);
  if (psxReady) {
    PsxState st;
    if (psx.poll(st)) {
      psxConnected = st.connected;
      lastPsxButtons = st.buttons;
    }
  }
  Serial.printf("[PSX] init=%s pad=%s\n",
                psxReady ? "OK" : "FAIL",
                psxConnected ? "CONNECTED" : "NO_PAD");

  setupWiFi();
  setupOtaAndMdns();
  setupWebServer();

  if (audioUdp.begin(AudioUdpPort)) {
    Serial.printf("[AUDIO] UDP listening on port %u\n",
                  static_cast<unsigned>(AudioUdpPort));
  }
  if (telemUdp.begin(TELEMETRY_UDP_PORT)) {
    Serial.printf("[TELEM] UDP listening on port %u\n",
                  static_cast<unsigned>(TELEMETRY_UDP_PORT));
  }
  streamServer.begin();
  Serial.printf("[STREAM] TCP listening on port %u\n",
                static_cast<unsigned>(STREAM_PORT));
  Serial.printf("[SYS] free_heap=%u frag=%u%% reset=%s\n",
                static_cast<unsigned>(ESP.getFreeHeap()),
                static_cast<unsigned>(ESP.getHeapFragmentation()),
                ESP.getResetReason().c_str());

  showReadyScreen();
  statsStartedAt = millis();
}

void loop() {
  const bool netReady = runningAp || (WiFi.status() == WL_CONNECTED);
  if (netReady) {
    if (!streamClient.connected() && streamClient.available() == 0 &&
        tcpBufPos >= tcpBufLen) {
      streamClient.stop();
      WiFiClient incoming = streamServer.accept();
      if (incoming.connected()) {
        incoming.setNoDelay(true);
        streamClient = incoming;
        resetTcpReader();
        frameActive = false;
        hasAudioSeq = false;
        audioQueueRead = 0;
        audioQueueWrite = 0;
        audioQueueSize = 0;
        audioPlaybackStarted = false;
        lastTcpPacketAt = millis();
        setDiscReason("none");
        Serial.println(F("[STREAM] TCP client connected"));
      }
    }
    if (streamClient.connected() || streamClient.available() > 0 ||
        tcpBufPos < tcpBufLen) {
      if (receiveTcpPacket(streamClient)) {
        lastTcpPacketAt = millis();
      } else if (streamClient.connected() &&
                 (millis() - lastTcpPacketAt > TcpIdleTimeoutMs)) {
        Serial.println(F("[STREAM] idle timeout; disconnecting"));
        abortStreamClient(streamClient, "idle_timeout");
      }
      if (!streamClient.connected()) {
        if (strcmp(lastDiscReason, "none") == 0) {
          setDiscReason("client_eof");
        }
        streamClient.stop();
        resetTcpReader();
        frameActive = false;
        Serial.println(F("[STREAM] TCP client disconnected"));
      }
    }
  }

  serviceAudio();
  serviceTelemetryUdp();
  webServer.handleClient();
  MDNS.update();
  ArduinoOTA.handle();
  serviceInput();
  reportStats();
  yield();
}
