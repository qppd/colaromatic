/*
 * uart_link_test_hmi — ESP32-S3 Waveshare 7″ panel side of the ColAromatic UART link test
 * ---------------------------------------------------------------------------
 * Wires:  HMI TX (GPIO43) → Mega RX1 (19)
 *         HMI RX (GPIO44) ← level shifter ← Mega TX1 (18)
 *         GND common
 *
 * What it does
 *   • Sends a LINK_BEACON every 500 ms (keeps the controller alive)
 *   • Periodically sends test commands: OP_SET_DUTY, OP_SET_MODE, OP_SET_FAN
 *   • Prints every LINK_STATE, LINK_ACK, and LINK_EVENT received
 *   • Detects link loss (no state frame for > 5 s)
 *
 * No display / LVGL — just the serial link.  Proves the frame path works
 * from the panel side.
 *
 * Required libs: none beyond the core.  Board: ESP32-S3 DevKit or Waveshare 7″.
 * Serial monitor (USB) prints everything so you can verify without the Mega.
 */

#include <Arduino.h>
#include <string.h>
#include "LinkFrames.h"

/* ---- config ----------------------------------------------------------- */
static const uint32_t BEACON_PERIOD_MS  = 500;
static const uint32_t CMD_PERIOD_MS     = 2000;   // send a test command every 2 s
static const uint32_t LINK_TIMEOUT_MS_  = 5000;    // mark offline after 5 s

/* ---- panel UART pins (Waveshare 7″ UART2 connector) -------------------- */
static const int RX_PIN = 44;   // UART2 connector RX ← Mega TX1 (18) through level shifter
static const int TX_PIN = 43;   // UART2 connector TX → Mega RX1 (19)

/* ---- frame buffer + seq ---------------------------------------------- */
static uint8_t  s_tx[sizeof(LinkHeader) + LINK_MAX_PAYLOAD];
static uint32_t s_seq = 1;

/* ---- CRC (from LinkFrames.h, inlined for the ESP32) -------------------- */
static uint16_t crc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= (uint16_t)data[i] << 8;
    for (int bit = 0; bit < 8; bit++)
      crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}

static uint16_t frameCrc(const LinkHeader *hdr, const uint8_t *payload, uint16_t len) {
  uint8_t buf[sizeof(LinkHeader)];
  memcpy(buf, hdr, sizeof(buf));
  buf[10] = buf[11] = 0;
  uint16_t c = crc16(buf, sizeof(buf));
  if (len > 0 && payload) {
    for (size_t i = 0; i < len; i++) {
      c ^= (uint16_t)payload[i] << 8;
      for (int b = 0; b < 8; b++)
        c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
  }
  return c;
}

/* ---- send a frame on Serial2 ------------------------------------------ */
static void sendFrame(uint8_t kind, uint8_t flags, const void *payload, uint16_t len, uint8_t repeats = 1) {
  LinkHeader hdr;
  hdr.magic      = LINK_MAGIC;
  hdr.version    = LINK_VERSION;
  hdr.kind       = kind;
  hdr.flags      = flags;
  hdr.seq        = s_seq++;
  hdr.payloadLen = len;
  hdr.crc        = 0;
  hdr.crc        = frameCrc(&hdr, (const uint8_t *)payload, len);

  memcpy(s_tx, &hdr, sizeof(hdr));
  if (len > 0 && payload) memcpy(s_tx + sizeof(hdr), payload, len);
  const uint16_t total = sizeof(hdr) + len;
  for (uint8_t i = 0; i < repeats; i++)
    Serial2.write(s_tx, total);
}

/* ---- beacon ----------------------------------------------------------- */
static void sendBeacon(uint32_t nowMs) {
  LinkBeacon bc;
  bc.uptimeMs  = nowMs;
  bc.hmiVersion = 1;
  bc.reserved   = 0;
  sendFrame(LINK_BEACON, 0, &bc, sizeof(bc));
}

/* ---- test commands ----------------------------------------------------- */
static uint8_t s_cmdCycle = 0;
static void sendTestCommand(uint32_t nowMs) {
  switch (s_cmdCycle) {
    case 0: {
      /* OP_SET_DUTY, a = 25 % */
      LinkCmd cmd; cmd.opcode = OP_SET_DUTY; cmd.a = 25; cmd.b = 0;
      sendFrame(LINK_CMD, 0, &cmd, sizeof(cmd), LINK_CMD_REPEATS);
      Serial.print(F("[HMI] CMD op="));
      Serial.print(OP_SET_DUTY);
      Serial.println(F(" a=25% (manual duty)"));
      break;
    }
    case 1: {
      /* OP_SET_MODE, a = MODE_AUTO (1) */
      LinkCmd cmd; cmd.opcode = OP_SET_MODE; cmd.a = 1; cmd.b = 0;
      sendFrame(LINK_CMD, 0, &cmd, sizeof(cmd), LINK_CMD_REPEATS);
      Serial.print(F("[HMI] CMD op="));
      Serial.print(OP_SET_MODE);
      Serial.println(F(" a=1 (auto mode)"));
      break;
    }
    case 2: {
      /* OP_SET_FAN, a = 100 */
      LinkCmd cmd; cmd.opcode = OP_SET_FAN; cmd.a = 100; cmd.b = 0;
      sendFrame(LINK_CMD, 0, &cmd, sizeof(cmd), LINK_CMD_REPEATS);
      Serial.print(F("[HMI] CMD op="));
      Serial.print(OP_SET_FAN);
      Serial.println(F(" a=100% (fan on)"));
      break;
    }
    case 3: {
      /* OP_SET_MOTOR, a = 1 (forward), b = 0 (default speed) */
      LinkCmd cmd; cmd.opcode = OP_SET_MOTOR; cmd.a = 1; cmd.b = 0;
      sendFrame(LINK_CMD, 0, &cmd, sizeof(cmd), LINK_CMD_REPEATS);
      Serial.print(F("[HMI] CMD op="));
      Serial.print(OP_SET_MOTOR);
      Serial.println(F(" a=1 (forward)"));
      break;
    }
    default: break;
  }
  s_cmdCycle = (s_cmdCycle + 1) % 4;
}

/* ---- receive path ------------------------------------------------------ */
static uint8_t  s_rx[sizeof(LinkHeader) + LINK_MAX_PAYLOAD];
static uint16_t s_rxLen = 0;
static uint16_t s_rxExpected = 0;
static uint32_t s_lastRxMs = 0;
static bool s_linkLive = false;

static void resetParser() { s_rxLen = 0; s_rxExpected = 0; }

static void pollRx() {
  while (Serial2.available() > 0) {
    uint8_t b = Serial2.read();
    if (s_rxLen == 0 && b != LINK_MAGIC) continue;
    if (s_rxLen >= sizeof(s_rx)) { resetParser(); continue; }
    s_rx[s_rxLen++] = b;

    if (s_rxLen == 2 && s_rx[1] != LINK_VERSION) {
      resetParser();
      if (b == LINK_MAGIC) { s_rx[0] = b; s_rxLen = 1; }
      continue;
    }
    if (!s_rxExpected && s_rxLen == sizeof(LinkHeader)) {
      LinkHeader hdr; memcpy(&hdr, s_rx, sizeof(hdr));
      if (hdr.payloadLen > LINK_MAX_PAYLOAD) { resetParser(); continue; }
      s_rxExpected = sizeof(LinkHeader) + hdr.payloadLen;
    }
    if (s_rxExpected && s_rxLen >= s_rxExpected) {
      LinkHeader hdr; memcpy(&hdr, s_rx, sizeof(hdr));
      bool ok = (hdr.magic == LINK_MAGIC &&
                 hdr.version == LINK_VERSION &&
                 hdr.payloadLen == (uint16_t)(s_rxExpected - sizeof(LinkHeader)) &&
                 frameCrc(&hdr, s_rx + sizeof(LinkHeader), hdr.payloadLen) == hdr.crc);
      if (ok) {
        s_lastRxMs = millis();
        s_linkLive = true;

        switch (hdr.kind) {
          case LINK_STATE: {
            LinkState st;
            if (hdr.payloadLen < sizeof(st)) break;
            memcpy(&st, s_rx + sizeof(LinkHeader), sizeof(st));
            Serial.print(F("[HMI] STATE received, seq="));
            Serial.print(hdr.seq);
            Serial.print(F(" temp="));
            Serial.print(st.tempC10 / 10.0, 1);
            Serial.print(F(" C  roast="));
            Serial.print(st.roastState);
            Serial.print(F("  duty="));
            Serial.print(st.dutyApp);
            Serial.print(F("  faults=0x"));
            Serial.print(st.faultsActive, HEX);
            Serial.println();
            break;
          }
          case LINK_ACK: {
            LinkAck ack;
            if (hdr.payloadLen < sizeof(ack)) break;
            memcpy(&ack, s_rx + sizeof(LinkHeader), sizeof(ack));
            Serial.print(F("[HMI] ACK  cmdSeq="));
            Serial.print(ack.cmdSeq);
            Serial.print(F(" op="));
            Serial.print(ack.opcode);
            Serial.print(F(" result="));
            Serial.print(ack.result);
            Serial.print(F(" text="));
            Serial.println(ack.text);
            break;
          }
          case LINK_EVENT: {
            LinkEvent ev;
            if (hdr.payloadLen < sizeof(ev)) break;
            memcpy(&ev, s_rx + sizeof(LinkHeader), sizeof(ev));
            ev.text[sizeof(ev.text) - 1] = '\0';
            Serial.print(F("[HMI] EVENT type="));
            Serial.print(ev.type);
            Serial.print(F(" text="));
            Serial.println(ev.text);
            break;
          }
          default:
            Serial.print(F("[HMI] unexpected frame kind="));
            Serial.println(hdr.kind);
        }
      } else {
        Serial.println(F("[HMI] CRC FAIL — dropping frame"));
      }
      resetParser();
    }
  }
}

/* ---- link watchdog ----------------------------------------------------- */
static void checkLink(uint32_t nowMs) {
  if (s_linkLive && (nowMs - s_lastRxMs) > LINK_TIMEOUT_MS_) {
    s_linkLive = false;
    Serial.println(F("[HMI] *** LINK LOST — no state frame for 5 s ***"));
  }
}

/* ---- setup / loop ------------------------------------------------------- */
void setup() {
  Serial.begin(115200);       // USB-CDC console
  delay(200);
  Serial.println(F("=== ColAromatic HMI UART link test ==="));
  Serial.println(F("UART2: RX=GPIO44, TX=GPIO43, 115200 8N1"));

  /* UART2 peripheral routed to the "UART2" header on GPIO44/43 (these are the
     ESP32-S3's default UART0 pins, reused here through the GPIO matrix). */
  Serial2.begin(LINK_UART_BAUD, SERIAL_8N1, RX_PIN, TX_PIN);

  resetParser();
  s_lastRxMs = 0;
  s_linkLive = false;
  s_seq = 1;

  /* Send initial beacon so the Mega knows we are alive */
  sendBeacon(millis());
  Serial.println(F("[HMI] initial beacon sent"));
}

void loop() {
  uint32_t now = millis();

  pollRx();
  checkLink(now);

  static uint32_t lastBeaconMs = 0;
  if ((now - lastBeaconMs) >= BEACON_PERIOD_MS) {
    lastBeaconMs = now;
    sendBeacon(now);
    /* Only print every 10th beacon to keep the log readable */
    if ((lastBeaconMs / 1000) % 10 == 0) {
      Serial.print(F("[HMI] beacon sent, uptime="));
      Serial.println(now);
    }
  }

  static uint32_t lastCmdMs = 0;
  if ((now - lastCmdMs) >= CMD_PERIOD_MS) {
    lastCmdMs = now;
    sendTestCommand(now);
  }

  delay(5);
}
