#include <Arduino.h>
#include <BleGamepad.h>

#ifndef DEBUG_SERIAL
#define DEBUG_SERIAL 1
#endif

namespace {
constexpr uint8_t PCM_PIN = 4;
constexpr uint8_t BUZZER_PIN = 2;
constexpr uint8_t BATTERY_ADC_PIN = 0;
constexpr uint8_t BATTERY_ENABLE_PIN = 7;
constexpr uint8_t GPIO9_MONITOR_PIN = 9;
constexpr uint8_t BUTTON_PINS[] = {21, 20, 6, 5};
constexpr bool BUZZER_ACTIVE_LOW = false;

constexpr uint16_t kPcmBitUs = 150;
constexpr uint16_t kSyncMinUs = 2500;
constexpr uint16_t kSyncMaxUs = 2900;
constexpr uint16_t kEdgeQueueSize = 256;
constexpr uint16_t kEdgeQueueMask = kEdgeQueueSize - 1;
constexpr uint16_t kMaxFrameBits = 192;
constexpr uint32_t kSignalTimeoutMs = 200;

struct EdgeSample {
  uint16_t durationUs;
};

EdgeSample edgeQueue[kEdgeQueueSize];
volatile uint16_t edgeHead = 0;
volatile uint16_t edgeTail = 0;
volatile bool edgeOverflow = false;
volatile uint32_t totalEdges = 0;
uint32_t lastEdgeUs = 0;
portMUX_TYPE edgeMux = portMUX_INITIALIZER_UNLOCKED;

BleGamepad gamepad("RC Controller", "ESP32-C3", 100);
uint8_t frameBits[kMaxFrameBits];
uint16_t frameBitCount = 0;
uint8_t nextBit = 0;
bool collectingFrame = false;
uint16_t channels[8] = {512, 512, 512, 512, 512, 512, 512, 512};
uint32_t lastValidFrameMs = 0;
uint32_t lastReportMs = 0;
uint32_t lastDiagnosticsMs = 0;
uint16_t lastFrameBitCount = 0;
uint16_t lastFramePrefix = 0;
uint32_t syncCount = 0;
uint32_t validFrameCount = 0;
uint32_t invalidFrameCount = 0;
uint32_t invalidRunCount = 0;
uint32_t frameOverflowCount = 0;
uint32_t edgeOverflowCount = 0;
uint16_t lastDurationUs = 0;
bool failsafeActive = true;

constexpr uint16_t kSixBitCodes[64] = {
    0x3F8, 0x3F3, 0x3E3, 0x3E7, 0x3C7, 0x3CF, 0x38F, 0x39F,
    0x0FF, 0x07F, 0x03F, 0x33F, 0x31F, 0x30F, 0x387, 0x3C3,
    0x0FC, 0x0F3, 0x0E7, 0x0CF, 0x3CC, 0x39C, 0x33C, 0x333,
    0x3F0, 0x3E0, 0x383, 0x307, 0x31C, 0x398, 0x38C, 0x338,
    0x0C7, 0x073, 0x067, 0x0E3, 0x0F8, 0x07C, 0x01F, 0x00F,
    0x0CC, 0x0C3, 0x063, 0x033, 0x330, 0x318, 0x30C, 0x303,
    0x03C, 0x078, 0x0F0, 0x0E0, 0x0C0, 0x3C0, 0x380, 0x300,
    0x060, 0x070, 0x030, 0x038, 0x018, 0x01C, 0x00C, 0x007};

constexpr uint8_t kCrcTable[16] = {
    0x6B, 0xD6, 0xC7, 0xE5, 0xA1, 0x29, 0x52, 0xA4,
    0x23, 0x46, 0x8C, 0x73, 0xE6, 0xA7, 0x25, 0x4A};

void IRAM_ATTR onPcmEdge() {
  const uint32_t nowUs = micros();
  const uint32_t durationUs = nowUs - lastEdgeUs;
  lastEdgeUs = nowUs;
  if (durationUs > UINT16_MAX) {
    return;
  }

  portENTER_CRITICAL_ISR(&edgeMux);
  ++totalEdges;
  const uint16_t nextHead = (edgeHead + 1) & kEdgeQueueMask;
  if (nextHead == edgeTail) {
    edgeOverflow = true;
  } else {
    edgeQueue[edgeHead].durationUs = static_cast<uint16_t>(durationUs);
    edgeHead = nextHead;
  }
  portEXIT_CRITICAL_ISR(&edgeMux);
}

bool popEdgeDuration(uint16_t &durationUs) {
  bool available = false;
  portENTER_CRITICAL(&edgeMux);
  if (edgeTail != edgeHead) {
    durationUs = edgeQueue[edgeTail].durationUs;
    edgeTail = (edgeTail + 1) & kEdgeQueueMask;
    available = true;
  }
  portEXIT_CRITICAL(&edgeMux);
  return available;
}

bool takeOverflow() {
  bool overflowed;
  portENTER_CRITICAL(&edgeMux);
  overflowed = edgeOverflow;
  edgeOverflow = false;
  portEXIT_CRITICAL(&edgeMux);
  return overflowed;
}

void resetFrameCapture() {
  frameBitCount = 0;
  collectingFrame = false;
  nextBit = 0;
}

bool decodeSymbol(uint16_t encoded, uint8_t &decoded) {
  for (uint8_t i = 0; i < 64; ++i) {
    if (kSixBitCodes[i] == encoded) {
      decoded = i;
      return true;
    }
  }
  return false;
}

bool decodePacket(const uint8_t *bits, uint16_t offset, bool inverted,
                  uint32_t &packet) {
  uint8_t groups[4] = {};
  uint16_t bitOffset = offset;

  for (uint8_t group = 0; group < 4; ++group) {
    uint16_t encoded = 0;
    for (uint8_t bit = 0; bit < 10; ++bit) {
      encoded = static_cast<uint16_t>(
          (encoded << 1) | (bits[bitOffset++] ^ inverted));
    }
    if (!decodeSymbol(encoded, groups[group])) {
      return false;
    }
  }

  packet = (static_cast<uint32_t>(groups[0]) << 18) |
           (static_cast<uint32_t>(groups[1]) << 12) |
           (static_cast<uint32_t>(groups[2]) << 6) |
           static_cast<uint32_t>(groups[3]);

  uint8_t expectedCrc = 0;
  for (uint8_t bit = 0; bit < 16; ++bit) {
    if (packet & (1UL << (8 + bit))) {
      expectedCrc ^= kCrcTable[bit];
    }
  }
  return static_cast<uint8_t>(packet) == expectedCrc;
}

uint16_t clampChannel(int32_t value) {
  if (value < 0) {
    return 0;
  }
  if (value > 1023) {
    return 1023;
  }
  return static_cast<uint16_t>(value);
}

bool decodeFrame() {
  for (uint8_t inverted = 0; inverted <= 1; ++inverted) {
    for (uint16_t headerOffset = 0; headerOffset <= 12; ++headerOffset) {
      bool oddFrame = false;
      uint8_t headerBits = 0;
      if (headerOffset + 8 <= frameBitCount &&
          frameBits[headerOffset + 0] == inverted &&
          frameBits[headerOffset + 1] == inverted &&
          frameBits[headerOffset + 2] == inverted &&
          frameBits[headerOffset + 3] == inverted &&
          frameBits[headerOffset + 4] == inverted &&
          frameBits[headerOffset + 5] == inverted &&
          frameBits[headerOffset + 6] == (1 ^ inverted) &&
          frameBits[headerOffset + 7] == (1 ^ inverted)) {
        oddFrame = true;
        headerBits = 8;
      } else if (headerOffset + 6 <= frameBitCount &&
                 frameBits[headerOffset + 0] == inverted &&
                 frameBits[headerOffset + 1] == inverted &&
                 frameBits[headerOffset + 2] == inverted &&
                 frameBits[headerOffset + 3] == inverted &&
                 frameBits[headerOffset + 4] == (1 ^ inverted) &&
                 frameBits[headerOffset + 5] == (1 ^ inverted)) {
        headerBits = 6;
      } else {
        continue;
      }

      const uint16_t payloadOffset = headerOffset + headerBits;
      if (payloadOffset + 160 > frameBitCount) {
        continue;
      }

      uint16_t position[4];
      uint8_t delta[4];
      bool packetsValid = true;
      for (uint8_t packetIndex = 0; packetIndex < 4; ++packetIndex) {
        uint32_t packet;
        if (!decodePacket(frameBits, payloadOffset + packetIndex * 40,
                          inverted, packet)) {
          packetsValid = false;
          break;
        }

        const uint8_t auxiliary = (packet >> 22) & 0x03;
        const uint8_t expectedAuxiliary = (packetIndex & 1) ? 0 : 2;
        if ((auxiliary & 0x02) != expectedAuxiliary) {
          packetsValid = false;
          break;
        }
        position[packetIndex] = (packet >> 8) & 0x03FF;
        delta[packetIndex] = (packet >> 18) & 0x0F;
      }
      if (!packetsValid) {
        continue;
      }

      for (uint8_t packetIndex = 0; packetIndex < 4; ++packetIndex) {
        const uint8_t positionChannel =
            static_cast<uint8_t>(packetIndex * 2 + (oddFrame ? 0 : 1));
        const uint8_t deltaChannel = positionChannel ^ 1;
        channels[positionChannel] = position[packetIndex];
        channels[deltaChannel] =
            clampChannel(static_cast<int32_t>(channels[deltaChannel]) +
                         (static_cast<int32_t>(delta[packetIndex]) - 8) * 4);
      }

      lastValidFrameMs = millis();
      failsafeActive = false;
      return true;
    }
  }

  return false;
}

void appendRun(uint16_t durationUs) {
  if (!collectingFrame) {
    return;
  }

  const uint16_t runBits =
      static_cast<uint16_t>((durationUs + kPcmBitUs / 2) / kPcmBitUs);
  const uint16_t expectedUs = runBits * kPcmBitUs;
  const uint16_t errorUs = durationUs > expectedUs
                               ? durationUs - expectedUs
                               : expectedUs - durationUs;
  if (runBits == 0 || runBits > 18 || errorUs > 60) {
    ++invalidRunCount;
    resetFrameCapture();
    return;
  }
  if (frameBitCount + runBits > kMaxFrameBits) {
    ++frameOverflowCount;
    resetFrameCapture();
    return;
  }

  const uint8_t runBit = nextBit;
  for (uint16_t i = 0; i < runBits; ++i) {
    frameBits[frameBitCount++] = runBit;
  }
  nextBit ^= 1;
}

void processEdgeDurations() {
  if (takeOverflow()) {
    ++edgeOverflowCount;
    resetFrameCapture();
  }

  uint16_t durationUs;
  while (popEdgeDuration(durationUs)) {
    lastDurationUs = durationUs;
    if (durationUs >= kSyncMinUs && durationUs <= kSyncMaxUs) {
      ++syncCount;
      if (collectingFrame) {
        lastFrameBitCount = frameBitCount;
        lastFramePrefix = 0;
        const uint16_t prefixBits =
            frameBitCount < 16 ? frameBitCount : 16;
        for (uint16_t i = 0; i < prefixBits; ++i) {
          lastFramePrefix =
              static_cast<uint16_t>((lastFramePrefix << 1) | frameBits[i]);
        }
        if (decodeFrame()) {
          ++validFrameCount;
        } else {
          ++invalidFrameCount;
        }
      }
      frameBitCount = 0;
      nextBit = 0;
      collectingFrame = true;
    } else {
      appendRun(durationUs);
    }
  }
}

#if DEBUG_SERIAL
void printDiagnostics() {
  const uint32_t nowMs = millis();
  if (nowMs - lastDiagnosticsMs < 1000) {
    return;
  }
  lastDiagnosticsMs = nowMs;

  uint32_t edges;
  portENTER_CRITICAL(&edgeMux);
  edges = totalEdges;
  portEXIT_CRITICAL(&edgeMux);

  Serial.printf(
      "PCM,edges=%lu,sync=%lu,ok=%lu,bad=%lu,runerr=%lu,frameovf=%lu,"
      "overflow=%lu,bits=%u,head=%04X,last_us=%u,ch=%u/%u/%u/%u\n",
      static_cast<unsigned long>(edges),
      static_cast<unsigned long>(syncCount),
      static_cast<unsigned long>(validFrameCount),
      static_cast<unsigned long>(invalidFrameCount),
      static_cast<unsigned long>(invalidRunCount),
      static_cast<unsigned long>(frameOverflowCount),
      static_cast<unsigned long>(edgeOverflowCount),
      static_cast<unsigned>(lastFrameBitCount),
      static_cast<unsigned>(lastFramePrefix),
      static_cast<unsigned>(lastDurationUs),
      static_cast<unsigned>(channels[0]),
      static_cast<unsigned>(channels[1]),
      static_cast<unsigned>(channels[2]),
      static_cast<unsigned>(channels[3]));
}
#endif

struct AxisCalibration {
  uint16_t rawLow;
  uint16_t rawCenter;
  uint16_t rawHigh;
  int16_t hidLow;
  int16_t hidCenter;
  int16_t hidHigh;
};

constexpr AxisCalibration kAxisCalibrations[] = {
    {164, 585, 863, -32767, 76, 32767},       // HID X: CH2
    {234, 588, 940, -32767, -1950, 32767},    // HID Y: CH1
    {180, 510, 864, -32767, 224, 32767},      // HID Z: CH4
    {0, 510, 1023, -32767, 0, 32767},         // HID RX: CH3
    {161, 510, 862, -32767, 0, 32767},        // HID RY: CH5
    {0, 510, 1023, -32767, 0, 32767},         // HID RZ: CH6
    {0, 510, 1023, -32767, 0, 32767},         // Kaydirici 1: CH7
    {0, 510, 1023, -32767, 0, 32767},         // Kaydirici 2: CH8
};

int16_t toCalibratedHidAxis(uint16_t channel, const AxisCalibration &calibration) {
  if (channel <= calibration.rawLow) {
    return calibration.hidLow;
  }
  if (channel >= calibration.rawHigh) {
    return calibration.hidHigh;
  }

  if (channel <= calibration.rawCenter) {
    const int32_t span = static_cast<int32_t>(calibration.hidCenter) -
                         static_cast<int32_t>(calibration.hidLow);
    const int32_t rawSpan =
        static_cast<int32_t>(calibration.rawCenter) -
        static_cast<int32_t>(calibration.rawLow);
    if (rawSpan == 0) {
      return calibration.hidCenter;
    }
    return static_cast<int16_t>(
        static_cast<int32_t>(calibration.hidLow) +
        ((static_cast<int32_t>(channel) -
          static_cast<int32_t>(calibration.rawLow)) *
         span) /
            rawSpan);
  }

  const int32_t span = static_cast<int32_t>(calibration.hidHigh) -
                       static_cast<int32_t>(calibration.hidCenter);
  const int32_t rawSpan =
      static_cast<int32_t>(calibration.rawHigh) -
      static_cast<int32_t>(calibration.rawCenter);
  if (rawSpan == 0) {
    return calibration.hidCenter;
  }
  return static_cast<int16_t>(
      static_cast<int32_t>(calibration.hidCenter) +
      ((static_cast<int32_t>(channel) -
        static_cast<int32_t>(calibration.rawCenter)) *
       span) /
          rawSpan);
}

void updateGamepad() {
  const uint32_t nowMs = millis();
  if (!failsafeActive && nowMs - lastValidFrameMs > kSignalTimeoutMs) {
    for (uint8_t i = 0; i < 8; ++i) {
      channels[i] = 512;
    }
    failsafeActive = true;
  }

  if (!gamepad.isConnected() || nowMs - lastReportMs < 20) {
    return;
  }

  gamepad.setHIDAxes(
      toCalibratedHidAxis(channels[1], kAxisCalibrations[0]),
      toCalibratedHidAxis(channels[0], kAxisCalibrations[1]),
      toCalibratedHidAxis(channels[3], kAxisCalibrations[2]),
      toCalibratedHidAxis(channels[5], kAxisCalibrations[3]),
      toCalibratedHidAxis(channels[2], kAxisCalibrations[4]),
      toCalibratedHidAxis(channels[4], kAxisCalibrations[5]),
      toCalibratedHidAxis(channels[6], kAxisCalibrations[6]),
      toCalibratedHidAxis(channels[7], kAxisCalibrations[7]));
  gamepad.sendReport();
  lastReportMs = nowMs;
}
}  // namespace

void setup() {
  digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LOW ? HIGH : LOW);
  pinMode(BUZZER_PIN, OUTPUT);

#if DEBUG_SERIAL
  Serial.begin(115200);
#endif
  pinMode(PCM_PIN, INPUT);
  for (uint8_t pin : BUTTON_PINS) {
    pinMode(pin, INPUT_PULLUP);
  }

  lastEdgeUs = micros();
  attachInterrupt(digitalPinToInterrupt(PCM_PIN), onPcmEdge, CHANGE);

  BleGamepadConfiguration configuration;
  configuration.setAutoReport(false);
  configuration.setButtonCount(sizeof(BUTTON_PINS));
  configuration.setHatSwitchCount(0);
  gamepad.begin(&configuration);

#if DEBUG_SERIAL
  Serial.println("RC Controller BLE gamepad ready");
  Serial.println("Channels 1-8 map to HID axes; GPIO4 is the PCM input.");
#endif
}

void loop() {
  processEdgeDurations();

  if (gamepad.isConnected()) {
    constexpr uint8_t buttonIds[] = {
        BUTTON_1, BUTTON_2, BUTTON_3, BUTTON_4};
    for (uint8_t i = 0; i < sizeof(BUTTON_PINS); ++i) {
      if (digitalRead(BUTTON_PINS[i]) == LOW) {
        gamepad.press(buttonIds[i]);
      } else {
        gamepad.release(buttonIds[i]);
      }
    }
  }

  updateGamepad();
#if DEBUG_SERIAL
  printDiagnostics();
#endif
  delay(1);
}
