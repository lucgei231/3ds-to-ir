#include <TFT_eSPI.h>

namespace {
constexpr uint8_t kIrReceiverPin = 27;
constexpr uint8_t kEdgeQueueSize = 16;
constexpr size_t kMaxTextBytes = 37;
constexpr size_t kMaxFrameBytes = kMaxTextBytes + 2;
constexpr size_t kBytesPerRow = 16;
constexpr size_t kTextCharsPerLine = 16;
constexpr size_t kMaxDisplayLines = 4;
constexpr int kTextLineHeight = 30;
constexpr uint32_t kZeroMinUs = 70000;
constexpr uint32_t kZeroMaxUs = 135000;
constexpr uint32_t kOneMinUs = 145000;
constexpr uint32_t kOneMaxUs = 270000;
constexpr uint32_t kSyncGapUs = 450000;
constexpr uint32_t kFrameEndGapUs = 650000;

TFT_eSPI display;
volatile uint8_t edgeHead = 0;
volatile uint8_t edgeTail = 0;
volatile bool edgeQueueOverflow = false;
uint32_t edgeTimes[kEdgeQueueSize];

uint8_t frameBytes[kMaxFrameBytes];
size_t frameByteCount = 0;
size_t expectedFrameBytes = 0;
uint8_t currentByte = 0;
uint8_t currentBitCount = 0;
uint32_t lastEdgeAt = 0;
uint32_t previousEdgeAt = 0;
bool havePreviousEdge = false;
bool frameActive = false;
bool frameInvalid = false;

void IRAM_ATTR onIrPulse() {
  const uint8_t next = (edgeHead + 1) % kEdgeQueueSize;
  if (next == edgeTail) {
    edgeQueueOverflow = true;
    return;
  }

  edgeTimes[edgeHead] = micros();
  edgeHead = next;
}

bool popEdge(uint32_t& edgeAt) {
  noInterrupts();
  if (edgeTail == edgeHead) {
    interrupts();
    return false;
  }

  edgeAt = edgeTimes[edgeTail];
  edgeTail = (edgeTail + 1) % kEdgeQueueSize;
  interrupts();
  return true;
}

void resetFrame() {
  frameByteCount = 0;
  expectedFrameBytes = 0;
  currentByte = 0;
  currentBitCount = 0;
  frameInvalid = false;
  frameActive = true;
}

void showWaitingScreen(const char* status) {
  display.fillScreen(TFT_BLACK);
  display.setTextColor(TFT_WHITE, TFT_BLACK);
  display.setTextSize(2);
  display.setCursor(8, 8);
  display.println("IR pulse text RX");
  display.println();
  display.println(status);
  display.println();
  display.println("GPIO27 input");
  display.println("0=100ms, 1=190ms");
  display.println("Sync gap: 550ms");
}

size_t wrapText(const char* text, size_t textLength,
                char lines[kMaxDisplayLines][kMaxTextBytes + 1]) {
  size_t lineCount = 1;
  size_t lineLength = 0;

  for (size_t i = 0; i < textLength; ++i) {
    char* line = lines[lineCount - 1];
    if (lineLength == kTextCharsPerLine) {
      if (text[i] == ' ') {
        if (lineCount == kMaxDisplayLines) {
          return lineCount;
        }
        ++lineCount;
        lineLength = 0;
        continue;
      }

      char* lastSpace = strrchr(line, ' ');
      if (lastSpace != nullptr) {
        const size_t split = static_cast<size_t>(lastSpace - line);
        char carry[kMaxTextBytes + 1];
        strcpy(carry, lastSpace + 1);
        line[split] = '\0';
        if (lineCount == kMaxDisplayLines) {
          return lineCount;
        }
        ++lineCount;
        strcpy(lines[lineCount - 1], carry);
        lineLength = strlen(carry);
      } else {
        if (lineCount == kMaxDisplayLines) {
          return lineCount;
        }
        ++lineCount;
        lineLength = 0;
      }
    }

    line = lines[lineCount - 1];
    line[lineLength++] = text[i];
    line[lineLength] = '\0';
  }

  return lineCount;
}

void showDecodedFrame() {
  bool valid = !frameInvalid && currentBitCount == 0 &&
               expectedFrameBytes > 0 &&
               frameByteCount == expectedFrameBytes;

  if (valid) {
    uint8_t checksum = 0;
    for (size_t i = 0; i + 1 < frameByteCount; ++i) {
      checksum ^= frameBytes[i];
    }
    valid = checksum == frameBytes[frameByteCount - 1];
  }

  char text[kMaxTextBytes + 1] = {};
  size_t textLength = 0;
  if (valid) {
    textLength = frameBytes[0];
    memcpy(text, frameBytes + 1, textLength);
  }

  Serial.printf("Decoded %u bytes%s:",
                static_cast<unsigned>(frameByteCount),
                valid ? "" : " (invalid frame)");
  for (size_t i = 0; i < frameByteCount; ++i) {
    Serial.printf(" %02X", frameBytes[i]);
  }
  Serial.println();
  if (valid) {
    Serial.print("Text: ");
    Serial.write(reinterpret_cast<const uint8_t*>(text), textLength);
    Serial.println();
  }

  display.fillScreen(TFT_BLACK);
  display.setTextColor(TFT_WHITE, TFT_BLACK);
  display.setTextSize(1);
  display.setCursor(8, 8);
  display.printf("%s: %u bytes",
                 valid ? "Decoded text" : "Decode failed",
                 static_cast<unsigned>(frameByteCount));

  for (size_t i = 0; i < frameByteCount; i += kBytesPerRow) {
    const size_t row = i / kBytesPerRow;
    const size_t end = (i + kBytesPerRow < frameByteCount)
                           ? i + kBytesPerRow
                           : frameByteCount;
    display.setCursor(8, 24 + static_cast<int>(row * 10));
    for (size_t j = i; j < end; ++j) {
      display.printf("%02X ", frameBytes[j]);
    }
  }

  const char* message = valid ? text : "Decode failed";
  char lines[kMaxDisplayLines][kMaxTextBytes + 1] = {};
  const size_t lineCount = wrapText(message, strlen(message), lines);
  const int textY = (240 - static_cast<int>(lineCount) * kTextLineHeight) / 2;
  display.setTextSize(3);
  for (size_t i = 0; i < lineCount; ++i) {
    const int textWidth = display.textWidth(lines[i]);
    display.setCursor((320 - textWidth) / 2,
                      textY + static_cast<int>(i) * kTextLineHeight);
    display.print(lines[i]);
  }
}

void processEdge(uint32_t edgeAt) {
  if (!havePreviousEdge) {
    havePreviousEdge = true;
    previousEdgeAt = edgeAt;
    return;
  }

  const uint32_t interval = edgeAt - previousEdgeAt;
  previousEdgeAt = edgeAt;

  if (interval >= kSyncGapUs) {
    resetFrame();
    lastEdgeAt = edgeAt;
    return;
  }
  if (!frameActive) {
    return;
  }

  lastEdgeAt = edgeAt;
  if (frameInvalid) {
    return;
  }

  uint8_t bit;
  if (interval >= kZeroMinUs && interval <= kZeroMaxUs) {
    bit = 0;
  } else if (interval >= kOneMinUs && interval <= kOneMaxUs) {
    bit = 1;
  } else {
    frameInvalid = true;
    return;
  }

  currentByte = static_cast<uint8_t>((currentByte << 1) | bit);
  if (++currentBitCount != 8) {
    return;
  }

  currentBitCount = 0;
  if (frameByteCount >= kMaxFrameBytes) {
    frameInvalid = true;
    return;
  }
  frameBytes[frameByteCount++] = currentByte;
  currentByte = 0;

  if (frameByteCount == 1) {
    if (frameBytes[0] == 0 || frameBytes[0] > kMaxTextBytes) {
      frameInvalid = true;
      return;
    }
    expectedFrameBytes = frameBytes[0] + 2;
  } else if (expectedFrameBytes > 0 &&
             frameByteCount > expectedFrameBytes) {
    frameInvalid = true;
  }
}

void handleEdgeQueueOverflow() {
  noInterrupts();
  edgeTail = edgeHead;
  edgeQueueOverflow = false;
  interrupts();

  frameActive = false;
  havePreviousEdge = false;
  Serial.println("IR edge queue overflow; discarded incomplete frame.");
  showWaitingScreen("Pulse queue overflow");
}
}

void setup() {
  Serial.begin(115200);
  pinMode(kIrReceiverPin, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(kIrReceiverPin), onIrPulse, FALLING);

  display.init();
  display.setRotation(1);
  showWaitingScreen("Waiting for 3DS text");
}

void loop() {
  if (edgeQueueOverflow) {
    handleEdgeQueueOverflow();
  }

  uint32_t edgeAt;
  while (popEdge(edgeAt)) {
    processEdge(edgeAt);
  }

  if (frameActive &&
      static_cast<uint32_t>(micros() - lastEdgeAt) >= kFrameEndGapUs) {
    frameActive = false;
    showDecodedFrame();
  }

  delay(1);
}
