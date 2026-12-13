#include <TFT_eSPI.h>

namespace {
constexpr uint8_t kIrReceiverPin = 27;
constexpr uint32_t kRefreshIntervalMs = 500;

TFT_eSPI display;
volatile uint32_t fallingEdges = 0;
uint32_t lastRefresh = 0;
}

void IRAM_ATTR onIrPulse() {
  ++fallingEdges;
}

void setup() {
  Serial.begin(115200);
  pinMode(kIrReceiverPin, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(kIrReceiverPin), onIrPulse, FALLING);

  display.init();
  display.setRotation(1);
  display.fillScreen(TFT_BLACK);
  display.setTextColor(TFT_WHITE, TFT_BLACK);
  display.setTextSize(2);
  display.setCursor(8, 8);
  display.println("IR link test");
  display.println();
  display.println("VS1838B on GPIO27");
  display.println("Watching for pulses");
  display.println();
  display.println("3DS uses IrDA-SIR;");
  display.println("this sensor expects");
  display.println("38 kHz remote IR.");
  display.println();
  display.println("Pulse edges / 0.5s:");
}

void loop() {
  const uint32_t now = millis();
  if (now - lastRefresh < kRefreshIntervalMs) {
    return;
  }
  lastRefresh = now;

  noInterrupts();
  const uint32_t edgeCount = fallingEdges;
  fallingEdges = 0;
  interrupts();

  Serial.printf("GPIO27 falling edges in 0.5s: %lu\n",
                static_cast<unsigned long>(edgeCount));

  display.fillRect(8, 208, 300, 24, TFT_BLACK);
  display.setCursor(8, 208);
  display.printf("%lu", static_cast<unsigned long>(edgeCount));
}
