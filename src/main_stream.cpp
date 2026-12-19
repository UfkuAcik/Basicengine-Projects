#define STREAM_ENABLE_I2S 1

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <stdio.h>
#include <user_interface.h>

#include "hal/i2s_audio_hal.h"
#include "hal/tiny_font.h"
#include "hal/vs23s010_hal.h"
#include "wifi_config.h"

Vs23s010Hal video;

namespace {
constexpr uint8_t VideoPacketType = 0x04;
constexpr uint8_t AudioPacketType = 0x02;
constexpr uint16_t AudioUdpPort = 5001;
constexpr uint16_t AudioPacketSamples = 256;
constexpr uint16_t AudioPacketHeaderBytes = 4;
constexpr uint16_t AudioUdpPacketBytes =
    AudioPacketHeaderBytes + AudioPacketSamples;
constexpr uint16_t AudioQueueCapacity = 8192;
constexpr uint16_t AudioPrebufferBytes = 1024;

I2sAudioHal audio;
WiFiServer streamServer(STREAM_PORT);
WiFiClient streamClient;
WiFiUDP audioUdp;
alignas(4) uint8_t videoLine[Vs23s010Hal::Width];
uint8_t audioUdpPacket[AudioUdpPacketBytes];
uint8_t audioQueue[AudioQueueCapacity];

bool audioReady = false;
bool audioPlaybackStarted = false;
bool frameActive = false;
bool pendingSwap = false;
uint8_t activeFrameId = 0;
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
uint32_t statsStartedAt = 0;
uint16_t audioQueueRead = 0;
uint16_t audioQueueWrite = 0;
uint16_t audioQueueSize = 0;

void showReadyAddress() {
#if WIFI_USE_AP == 1
  const IPAddress ip = WiFi.softAPIP();
#else
  const IPAddress ip = WiFi.localIP();
#endif
  char readyText[40];
  snprintf(readyText, sizeof(readyText), "READY %u.%u.%u.%u:%u",
           static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
           static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]),
           static_cast<unsigned>(STREAM_PORT));
  Serial.println(readyText);
  drawText(4, 4, readyText, 0x9c, 0x00);
  video.swapBuffers();
}

void publishCurrentFrame() {
  pendingSwap = true;
  ++completedFrames;
}

void servicePendingSwap() {
  if (pendingSwap && video.isInVBlank()) {
    const uint32_t swapStartedAt = micros();
    video.swapBuffersNow();
    swapTimeUs += micros() - swapStartedAt;
    ++swapCount;
    pendingSwap = false;
  }
}

void serviceAudioQueue();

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
    if (packetSize <= AudioUdpPacketBytes) {
      const int bytesRead = audioUdp.read(audioUdpPacket, packetSize);
      if (bytesRead == packetSize && packetSize >= AudioPacketHeaderBytes) {
        const uint16_t sampleCount =
            static_cast<uint16_t>(audioUdpPacket[2]) |
            (static_cast<uint16_t>(audioUdpPacket[3]) << 8);
        if (audioUdpPacket[0] == AudioPacketType &&
            sampleCount <= AudioPacketSamples &&
            packetSize == AudioPacketHeaderBytes + sampleCount) {
          receivedBytes += static_cast<uint32_t>(packetSize);
          queueAudioSamples(audioUdpPacket + AudioPacketHeaderBytes,
                            sampleCount);
        } else {
          Serial.println(F("[AUDIO] invalid UDP packet; discarding"));
        }
      } else {
        Serial.println(F("[AUDIO] incomplete UDP packet; discarding"));
      }
    } else {
      while (audioUdp.available() > 0) {
        audioUdp.read();
      }
      Serial.println(F("[AUDIO] oversized UDP packet; discarding"));
    }
    packetSize = audioUdp.parsePacket();
  }
}

void serviceAudio() {
  serviceAudioUdp();
  serviceAudioQueue();
}

bool readExact(WiFiClient& client, uint8_t* destination, size_t length) {
  size_t got = 0;
  while (got < length) {
    serviceAudio();
    const int count = client.read(destination + got, length - got);
    if (count > 0) {
      got += static_cast<size_t>(count);
      serviceAudio();
    } else if (!client.connected()) {
      return false;
    } else {
      servicePendingSwap();
      yield();
    }
  }
  return true;
}

bool decodeCompressedFrame(WiFiClient& client, uint8_t frameId, uint8_t flags,
                           uint16_t payloadLength) {
  uint16_t remaining = payloadLength;
  while (remaining > 0) {
    if (remaining < 3) {
      Serial.println(F("[VIDEO] incomplete row record; disconnecting"));
      client.stop();
      return false;
    }

    uint8_t rowHeader[3];
    if (!readExact(client, rowHeader, sizeof(rowHeader))) {
      Serial.println(F("[STREAM] connection closed during row header"));
      return false;
    }
    remaining -= sizeof(rowHeader);
    const uint8_t rowY = rowHeader[0];
    const uint16_t rleLength =
        static_cast<uint16_t>(rowHeader[1]) |
        (static_cast<uint16_t>(rowHeader[2]) << 8);
    if (rowY >= Vs23s010Hal::Height || rleLength == 0 ||
        rleLength > remaining) {
      Serial.println(F("[VIDEO] invalid row record; disconnecting"));
      client.stop();
      return false;
    }

    uint16_t rleRemaining = rleLength;
    uint16_t outputLength = 0;
    while (rleRemaining > 0) {
      uint8_t control = 0;
      if (!readExact(client, &control, 1)) {
        Serial.println(F("[STREAM] connection closed during RLE data"));
        return false;
      }
      --rleRemaining;
      if (control < 128) {
        const uint16_t literalLength =
            static_cast<uint16_t>(control) + 1;
        if (literalLength > rleRemaining ||
            literalLength > Vs23s010Hal::Width - outputLength ||
            !readExact(client, videoLine + outputLength, literalLength)) {
          Serial.println(F("[VIDEO] invalid RLE literal; disconnecting"));
          client.stop();
          return false;
        }
        rleRemaining -= literalLength;
        outputLength += literalLength;
      } else {
        const uint16_t runLength =
            static_cast<uint16_t>(control) - 126;
        uint8_t pixel = 0;
        if (rleRemaining == 0 ||
            runLength > Vs23s010Hal::Width - outputLength ||
            !readExact(client, &pixel, 1)) {
          Serial.println(F("[VIDEO] invalid RLE run; disconnecting"));
          client.stop();
          return false;
        }
        --rleRemaining;
        memset(videoLine + outputLength, pixel, runLength);
        outputLength += runLength;
      }
    }
    remaining -= rleLength;
    if (outputLength != Vs23s010Hal::Width) {
      Serial.println(F("[VIDEO] decoded row is not 256 pixels; disconnecting"));
      client.stop();
      return false;
    }

    const uint32_t spiStartedAt = micros();
    const bool rowWritten =
        video.writeScanlineBoth(rowY, videoLine, sizeof(videoLine));
    spiWriteTimeUs += micros() - spiStartedAt;
    ++spiWriteCount;
    if (!rowWritten) {
      Serial.println(F("[VIDEO] VRAM scanline write failed"));
      frameActive = false;
      client.stop();
      return false;
    }
    serviceAudio();
  }

  receivedBytes += static_cast<uint32_t>(payloadLength) + 5;
  compressedVideoBytes += static_cast<uint32_t>(payloadLength) + 5;
  if (frameActive && frameId != activeFrameId) {
    Serial.println(F("[VIDEO] frame id changed before frame-end flag"));
  }
  activeFrameId = frameId;
  frameActive = true;
  if ((flags & 0x01U) != 0) {
    publishCurrentFrame();
    frameActive = false;
  }
  return true;
}

bool receiveTcpPacket(WiFiClient& client) {
  if (client.available() <= 0) {
    return false;
  }

  const uint32_t packetReadStartedAt = micros();
  uint8_t packetType = 0;
  if (!readExact(client, &packetType, 1)) {
    Serial.println(F("[STREAM] connection closed during packet header"));
    return false;
  }

  if (packetType == VideoPacketType) {
    uint8_t header[4];
    if (!readExact(client, header, sizeof(header))) {
      Serial.println(F("[STREAM] connection closed during video header"));
      return false;
    }
    const uint16_t payloadLength =
        static_cast<uint16_t>(header[2]) |
        (static_cast<uint16_t>(header[3]) << 8);
    const bool frameDecoded =
        decodeCompressedFrame(client, header[0], header[1], payloadLength);
    tcpReadTimeUs += micros() - packetReadStartedAt;
    ++tcpReadCount;
    return frameDecoded;
  }

  Serial.println(F("[STREAM] unknown packet type; disconnecting"));
  client.stop();
  return false;
}

void reportStats() {
  const uint32_t now = millis();
  const uint32_t elapsed = now - statsStartedAt;
  if (elapsed < 2000) {
    return;
  }

  const uint32_t fpsTenths = static_cast<uint32_t>(
      (static_cast<uint64_t>(completedFrames) * 10000ULL) / elapsed);
  const uint32_t kbPerSecond = static_cast<uint32_t>(
      (static_cast<uint64_t>(receivedBytes) * 1000ULL) / (1024ULL * elapsed));
  const uint32_t compressedKbPerSecond = static_cast<uint32_t>(
      (static_cast<uint64_t>(compressedVideoBytes) * 1000ULL) /
      (1024ULL * elapsed));
  const uint32_t averageReadUs =
      tcpReadCount == 0 ? 0 : tcpReadTimeUs / tcpReadCount;
  const uint32_t averageSpiUs =
      spiWriteCount == 0 ? 0 : spiWriteTimeUs / spiWriteCount;
  const uint32_t averageSwapUs =
      swapCount == 0 ? 0 : swapTimeUs / swapCount;
  Serial.printf("[STREAM] FPS=%lu.%lu compressed_KB/s=%lu total_KB/s=%lu read_us=%lu spi_us=%lu swap_us=%lu audio_drop=%lu phy=%u rssi=%d heap=%u\n",
                static_cast<unsigned long>(fpsTenths / 10),
                static_cast<unsigned long>(fpsTenths % 10),
                static_cast<unsigned long>(compressedKbPerSecond),
                static_cast<unsigned long>(kbPerSecond),
                static_cast<unsigned long>(averageReadUs),
                static_cast<unsigned long>(averageSpiUs),
                static_cast<unsigned long>(averageSwapUs),
                static_cast<unsigned long>(audioDroppedPackets),
                static_cast<unsigned>(wifi_get_phy_mode()),
                static_cast<int>(WiFi.RSSI()), ESP.getFreeHeap());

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
  statsStartedAt = now;
}
}

void setup() {
  Serial.begin(115200);
  Serial.println(F("[STREAM] BASIC Engine Wi-Fi TV receiver"));

  if (!video.begin(false)) {
    Serial.println(F("[VS23] NTSC initialization failed"));
    while (true) {
      yield();
    }
  }

#if STREAM_ENABLE_I2S
  audioReady = audio.begin(8000);
  Serial.println(audioReady ? F("[I2S] 8 kHz input ready")
                            : F("[I2S] initialization failed"));
#else
  audioReady = false;
  Serial.println(F("[I2S] disabled for streaming throughput test"));
#endif

  if (!video.setSpiClockHz(STREAM_SPI_HZ)) {
    Serial.println(F("[VS23] failed to set streaming SPI clock"));
    while (true) {
      yield();
    }
  }

#if WIFI_USE_AP == 1
  WiFi.mode(WIFI_AP);
  WiFi.setPhyMode(WIFI_PHY_MODE_11N);
  WiFi.setOutputPower(14.0f);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  wifi_set_sleep_type(NONE_SLEEP_T);
  const IPAddress apIp(192, 168, 4, 1);
  const IPAddress apSubnet(255, 255, 255, 0);
  if (!WiFi.softAPConfig(apIp, apIp, apSubnet)) {
    Serial.println(F("[WIFI] failed to configure AP address"));
    while (true) {
      yield();
    }
  }
  if (!WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS, 6)) {
    Serial.println(F("[WIFI] failed to start AP"));
    while (true) {
      yield();
    }
  }
  Serial.printf("[WIFI] AP %s started on channel 6\n", WIFI_AP_SSID);
#else
  WiFi.mode(WIFI_STA);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  wifi_set_sleep_type(NONE_SLEEP_T);
  WiFi.setPhyMode(WIFI_PHY_MODE_11N);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.printf("[WIFI] connecting to %s\n", WIFI_SSID);
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    yield();
  }
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  wifi_set_sleep_type(NONE_SLEEP_T);
#endif

  showReadyAddress();
  if (!audioUdp.begin(AudioUdpPort)) {
    Serial.println(F("[AUDIO] UDP port 5001 failed to start"));
  } else {
    Serial.println(F("[AUDIO] UDP listening on port 5001"));
  }
  streamServer.begin();
  Serial.printf("[STREAM] TCP listening on port %u\n",
                static_cast<unsigned>(STREAM_PORT));
  statsStartedAt = millis();
}

void loop() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!streamClient.connected() && streamClient.available() == 0) {
      streamClient.stop();
      WiFiClient incoming = streamServer.accept();
      if (incoming.connected()) {
        incoming.setNoDelay(true);
        streamClient = incoming;
        Serial.println(F("[STREAM] TCP client connected"));
      }
    }
    if (streamClient.connected() || streamClient.available() > 0) {
      while (receiveTcpPacket(streamClient)) {
        servicePendingSwap();
        serviceAudio();
      }
      if (!streamClient.connected() && streamClient.available() == 0) {
        streamClient.stop();
        frameActive = false;
        Serial.println(F("[STREAM] TCP client disconnected"));
      }
    }
  }
  serviceAudio();
  servicePendingSwap();
  reportStats();
  yield();
}
