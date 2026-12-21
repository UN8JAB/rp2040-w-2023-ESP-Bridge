// esp_bridge - transparent USB CDC <-> UART0 bridge, RP2040 -> ESP8285
//
// Build : PlatformIO, see platformio.ini (board = pico, core = earlephilhower,
//         2 MB flash, no FS). NEVER rpipicow - wrong radio (CYW43).
// Wiring: GP0 = RP TX -> ESP RX, GP1 = RP RX <- ESP TX (on-board)
//
// Behaviour:
//  1. For CAPTURE_MS after power-up UART0 listens at 74880 baud and stores
//     whatever the ESP8285 sends in RAM.
//  2. Then UART0 switches to 115200 and the bridge becomes fully transparent:
//     nothing is ever printed on its own, so esptool traffic stays clean.
//  3. BOOTSEL (button near USB):
//       short press (< 0.8 s) - print status: boot capture, current baud, counters
//       long press (>= 0.8 s) - toggle UART baud 115200 <-> 74880 (live).
//     74880 is for reading the ESP ROM log after resetting the ESP with its
//     reset pad. Switch back to 115200 before esptool / AT.
//     Do NOT press BOOTSEL while esptool is running.

#include <Arduino.h>

static const uint8_t  PIN_ESP_TX  = 0;       // RP GP0 -> ESP RX
static const uint8_t  PIN_ESP_RX  = 1;       // RP GP1 <- ESP TX
static const uint32_t ROM_BAUD    = 74880;   // ESP8266 ROM bootloader baud
static const uint32_t BRIDGE_BAUD = 115200;  // esptool / AT default
static const uint32_t CAPTURE_MS  = 1500;
static const uint32_t BTN_POLL_MS = 50;
static const uint32_t LONG_PRESS_MS = 800;
static const uint32_t LED_HOLD_MS = 20;

static uint8_t  bootLog[4096];
static size_t   bootLogLen = 0;
static uint8_t  xfer[256];
static uint32_t curBaud = BRIDGE_BAUD;
static uint32_t bytesToEsp = 0;
static uint32_t bytesFromEsp = 0;
static uint32_t lastActivity = 0;
static uint32_t lastBtnPoll = 0;
static bool     btnPrev = false;
static uint32_t btnDownAt = 0;

static void uartBegin(uint32_t baud) {
  Serial1.setTX(PIN_ESP_TX);
  Serial1.setRX(PIN_ESP_RX);
  Serial1.setFIFOSize(1024);
  Serial1.begin(baud);
  curBaud = baud;
}

static void captureBootLog() {
  uartBegin(ROM_BAUD);
  digitalWrite(LED_BUILTIN, HIGH);
  const uint32_t t0 = millis();
  while (millis() - t0 < CAPTURE_MS) {
    while (Serial1.available() && bootLogLen < sizeof(bootLog)) {
      bootLog[bootLogLen++] = (uint8_t)Serial1.read();
    }
  }
  digitalWrite(LED_BUILTIN, LOW);
  Serial1.end();
}

static void printStatus() {
  Serial.println();
  Serial.println("[INFO] esp_bridge: transparent USB CDC <-> UART0 bridge, RP2040 -> ESP8285");
  Serial.println("[INFO] ===== esp_bridge status =====");
  Serial.printf("[INFO] Boot capture @%lu baud, first %lu ms: %u bytes\r\n",
                (unsigned long)ROM_BAUD, (unsigned long)CAPTURE_MS, (unsigned)bootLogLen);
  Serial.println("[INFO] ---- boot log begin ----");
  for (size_t i = 0; i < bootLogLen; i++) {
    const uint8_t c = bootLog[i];
    const bool printable = (c >= 0x20 && c < 0x7F) || c == '\r' || c == '\n';
    Serial.write(printable ? c : '.');
  }
  Serial.println();
  Serial.println("[INFO] ---- boot log end ----");
  Serial.printf("[INFO] Bridge @%lu baud: USB->ESP %lu bytes, ESP->USB %lu bytes\r\n",
                (unsigned long)curBaud, (unsigned long)bytesToEsp, (unsigned long)bytesFromEsp);
}

static void toggleBaud() {
  const uint32_t next = (curBaud == BRIDGE_BAUD) ? ROM_BAUD : BRIDGE_BAUD;
  Serial1.end();
  uartBegin(next);
  Serial.printf("\r\n[INFO] UART0 baud -> %lu\r\n", (unsigned long)curBaud);
}

void setup() {
  // No delay and no prints here: the ESP ROM log appears within the first
  // ~100 ms after power-up, and any startup text could reach esptool.
  pinMode(LED_BUILTIN, OUTPUT);
  captureBootLog();          // must run first: ESP boots together with RP
  uartBegin(BRIDGE_BAUD);
  Serial.begin(115200);      // USB CDC, baud value is ignored
  Serial.setTimeout(0);
}

void loop() {
  const uint32_t now = millis();

  int n = Serial.available();
  if (n > 0) {
    n = Serial.readBytes(xfer, min(n, (int)sizeof(xfer)));
    Serial1.write(xfer, n);
    bytesToEsp += n;
    lastActivity = now;
  }

  n = Serial1.available();
  if (n > 0) {
    n = Serial1.readBytes(xfer, min(n, (int)sizeof(xfer)));
    Serial.write(xfer, n);
    bytesFromEsp += n;
    lastActivity = now;
  }

  digitalWrite(LED_BUILTIN, (now - lastActivity) < LED_HOLD_MS ? HIGH : LOW);

  if (now - lastBtnPoll >= BTN_POLL_MS) {   // BOOTSEL read briefly stalls flash, keep it rare
    lastBtnPoll = now;
    const bool btn = BOOTSEL;
    if (btn && !btnPrev) btnDownAt = now;
    if (!btn && btnPrev) {                  // act on release
      if (now - btnDownAt >= LONG_PRESS_MS) toggleBaud();
      else printStatus();
    }
    btnPrev = btn;
  }
}
