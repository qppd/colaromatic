/*
 * uart_link_test_mega — Arduino Mega 2560 side of the ColAromatic UART link test
 * ---------------------------------------------------------------------------
 * Wires:  Mega TX1 (19) → level shifter → HMI RX (GPIO15)
 *         Mega RX1 (18) ← HMI TX (GPIO16)
 *         GND common
 *
 * What it does
 *   • Sends a LINK_STATE frame every 500 ms (fake telemetry so the HMI can
 *     prove it is receiving and parsing frames)
 *   • Accepts LINK_BEACON and LINK_CMD frames from the HMI
 *   • Responds to every LINK_CMD with a LINK_ACK
 *   • Periodically emits a LINK_EVENT for visibility
 *
 * No real sensors — just proves the frame path works end to end.
 *
 * Required libs: none beyond the core.  Board: Arduino Mega 2560.
 * Serial monitor (USB) also prints everything so you can verify from the
 * Mega side without the HMI.
 */

#include <Arduino.h>
#include <string.h>
#include "LinkFrames.h"

/* ---- config ----------------------------------------------------------- */
static const uint32_t STATE_PERIOD_MS  = 500;
static const uint32_t EVENT_PERIOD_MS   = 2000;
static const uint8_t  HMI_VERSION      = 1;

/* ---- frame buffer + seq ---------------------------------------------- */
static uint8_t  s_tx[sizeof(LinkHeader) + LINK_MAX_PAYLOAD];
static uint32_t s_seq = 1;

/* ---- CRC (from LinkFrames.h, inlined for the Mega) --------------------- */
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

/* ---- send a frame on Serial1 ------------------------------------------ */
static void sendFrame(uint8_t kind, uint8_t flags, const void *payload, uint16_t len) {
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
  Serial1.write(s_tx, sizeof(hdr) + len);
}

/* ---- fake telemetry ---------------------------------------------------- */
static void sendFakeState(uint32_t nowMs) {
  LinkState st;
  memset(&st, 0, sizeof(st));
  st.uptimeMs     = nowMs;
  st.sessionMs    = 0;
  st.tempC10      = 250;         // 25.0 °C ambient
  st.rorCpm10     = 0;
  st.setpointC10  = 2000;        // 200.0 °C
  st.tempQuality  = 0;           // TEMP_OK
  st.roastState   = 0;          // ROAST_IDLE
  st.mode         = 1;          // MODE_AUTO
  st.stage        = 0;          // STAGE_CHARGE
  st.stageMethod  = 5;          // METHOD_SESSION
  st.stageConfirmed = 0;
  st.dutyCmd      = 0;
  st.dutyApp      = 0;
  st.fanPct       = 0;
  st.relayOn      = 0;
  st.profileIdx   = 0xFF;
  st.endpointPending = 0;
  st.faultsActive   = 0;
  st.faultsLatched  = 0;
  st.clearHz    = 12000;        // arbitrary fake
  st.gasOhmMilli  = 2500000;    // 2.5 MΩ fake
  st.colorStatus  = 0;          // COLOR_UNCALIBRATED
  st.roastScore   = 50;
  st.motorOn      = 0;
  st.motorDir     = 0;
  st.redHz        = 10000;
  st.greenHz      = 9000;
  st.blueHz       = 7000;
  st.humidityPct10 = 550;       // 55.0 %
  st.pressureHpa10 = 10130;    // 1013.0 hPa
  st.enoseTempC10  = 280;      // 28.0 °C
  st.motorSpeedSps = 0;

  sendFrame(LINK_STATE, 0, &st, sizeof(st));
  Serial.print(F("[Mega] STATE sent (seq="));
  Serial.print(s_seq - 1);
  Serial.println(F(") temp=25.0C"));
}

static void sendEvent(uint32_t nowMs) {
  LinkEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.sessionMs = 0;
  ev.type      = 8;             // EV_ROAST_HEARTBEAT
  ev.text[0]   = 'h';
  ev.text[1]   = 'e';
  ev.text[2]   = 'a';
  ev.text[3]   = 'r';
  ev.text[4]   = 't';
  ev.text[5]   = 'b';
  ev.text[6]   = 'e';
  ev.text[7]   = 'a';
  ev.text[8]   = 't';
  ev.text[9]   = 0;
  sendFrame(LINK_EVENT, 0, &ev, sizeof(ev));
  Serial.println(F("[Mega] EVENT sent (heartbeat)"));
}

/* ---- receive path ------------------------------------------------------ */
static uint8_t  s_rx[sizeof(LinkHeader) + LINK_MAX_PAYLOAD];
static uint16_t s_rxLen = 0;
static uint16_t s_rxExpected = 0;

static void resetParser() { s_rxLen = 0; s_rxExpected = 0; }

static void pollRx() {
  while (Serial1.available() > 0) {
    uint8_t b = Serial1.read();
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
        switch (hdr.kind) {
          case LINK_BEACON: {
            Serial.print(F("[Mega] BEACON received, seq="));
            Serial.println(hdr.seq);
            LinkBeacon bc;
            memcpy(&bc, s_rx + sizeof(LinkHeader), sizeof(bc));
            Serial.print(F("[Mega]   hmi uptime="));
            Serial.print(bc.uptimeMs);
            Serial.println(F(" ms, version="));
            Serial.println(bc.hmiVersion);
            break;
          }
          case LINK_CMD: {
            LinkCmd cmd;
            if (hdr.payloadLen < sizeof(cmd)) break;
            memcpy(&cmd, s_rx + sizeof(LinkHeader), sizeof(cmd));
            Serial.print(F("[Mega] CMD received, op="));
            Serial.print(cmd.opcode);
            Serial.print(F(" a="));
            Serial.print(cmd.a);
            Serial.print(F(" b="));
            Serial.println(cmd.b);

            /* Reply with ACK */
            LinkAck ack;
            memset(&ack, 0, sizeof(ack));
            ack.cmdSeq = hdr.seq;
            ack.faults = 0;
            ack.result = 0;         // ACK_OK
            ack.opcode = cmd.opcode;
            strncpy(ack.text, "OK", sizeof(ack.text) - 1);
            sendFrame(LINK_ACK, 0, &ack, sizeof(ack));
            Serial.print(F("[Mega] ACK sent for op="));
            Serial.println(cmd.opcode);
            break;
          }
          default:
            Serial.print(F("[Mega] unexpected frame kind="));
            Serial.println(hdr.kind);
        }
      } else {
        Serial.println(F("[Mega] CRC FAIL — dropping frame"));
      }
      resetParser();
    }
  }
}

/* ---- setup / loop ------------------------------------------------------- */
void setup() {
  Serial.begin(115200);
  Serial1.begin(LINK_UART_BAUD);
  delay(200);
  Serial.println(F("=== ColAromatic Mega UART link test ==="));
  Serial.println(F("Waiting for HMI beacons..."));
}

void loop() {
  uint32_t now = millis();

  pollRx();

  static uint32_t lastStateMs  = 0;
  static uint32_t lastEventMs  = 0;

  if ((now - lastStateMs) >= STATE_PERIOD_MS) {
    lastStateMs = now;
    sendFakeState(now);
  }

  if ((now - lastEventMs) >= EVENT_PERIOD_MS) {
    lastEventMs = now;
    sendEvent(now);
  }

  delay(5);
}
