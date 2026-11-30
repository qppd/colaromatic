#include "serial_link.h"

#include <string.h>
#include <stdio.h>

#include "hmi_data.h"

namespace {

/* One frame in flight is enough: a UART at 115200 delivers ~11.5 bytes/ms and
   the controller sends at most one state frame per LINK_STATE_PERIOD_MS. */
uint8_t s_rx[sizeof(LinkHeader) + LINK_MAX_PAYLOAD];
uint16_t s_rxLen = 0;
uint16_t s_rxExpected = 0;

uint32_t s_seq = 1;
uint32_t s_lastRxMs = 0;       // 0 = nothing heard since boot
bool s_heard = false;
uint32_t s_lastBeaconMs = 0;
bool s_forceBeacon = false;

void resetParser() {
  s_rxLen = 0;
  s_rxExpected = 0;
}

bool sendFrame(uint8_t kind, uint8_t flags, uint32_t seq, const void *payload,
               uint16_t len, uint8_t repeat) {
  if (len > LINK_MAX_PAYLOAD) return false;

  uint8_t buf[sizeof(LinkHeader) + LINK_MAX_PAYLOAD];
  LinkHeader hdr;
  hdr.magic = LINK_MAGIC;
  hdr.version = LINK_VERSION;
  hdr.kind = kind;
  hdr.flags = flags;
  hdr.seq = seq;
  hdr.payloadLen = len;
  hdr.crc = 0;
  hdr.crc = linkFrameCrc(&hdr, (const uint8_t *)payload, len);

  memcpy(buf, &hdr, sizeof(hdr));
  if (len > 0 && payload != nullptr) {
    memcpy(buf + sizeof(hdr), payload, len);
  }

  const uint16_t total = (uint16_t)(sizeof(hdr) + len);
  for (uint8_t i = 0; i < repeat; i++) {
    Serial2.write(buf, total);
  }
  return true;
}

void handleFrame(const LinkHeader &hdr, const uint8_t *payload, uint32_t now) {
  switch (hdr.kind) {
    case LINK_STATE: {
      if (hdr.payloadLen < sizeof(LinkState)) return;
      LinkState st;
      memcpy(&st, payload, sizeof(st));
      hmiOnState(st, now);
      return;
    }
    case LINK_ACK: {
      if (hdr.payloadLen < sizeof(LinkAck)) return;
      LinkAck ack;
      memcpy(&ack, payload, sizeof(ack));
      hmiOnAck(ack, now);
      return;
    }
    case LINK_EVENT: {
      if (hdr.payloadLen < sizeof(LinkEvent)) return;
      LinkEvent ev;
      memcpy(&ev, payload, sizeof(ev));
      /* The frame carries a NUL-padded char array; force termination in case a
         sender filled it completely. */
      ev.text[sizeof(ev.text) - 1] = '\0';
      hmiOnEvent(ev, now);
      return;
    }
    default:
      return;  // beacons/commands are controller-bound
  }
}

/* Drain the UART, resynchronising on MAGIC/VERSION after noise or a partial
   frame. A frame is only handed to the UI after the length and CRC pass. */
void poll() {
  while (Serial2.available() > 0) {
    const uint8_t b = (uint8_t)Serial2.read();

    if (s_rxLen == 0 && b != LINK_MAGIC) {
      continue;  // idle noise between frames
    }
    if (s_rxLen >= sizeof(s_rx)) {
      resetParser();
    }

    s_rx[s_rxLen++] = b;

    if (s_rxLen == 2 && s_rx[1] != LINK_VERSION) {
      /* Not a frame: restart, but keep this byte if it is itself a magic. */
      resetParser();
      if (b == LINK_MAGIC) {
        s_rx[0] = b;
        s_rxLen = 1;
      }
      continue;
    }

    if (!s_rxExpected && s_rxLen == sizeof(LinkHeader)) {
      LinkHeader hdr;
      memcpy(&hdr, s_rx, sizeof(hdr));
      if (hdr.payloadLen > LINK_MAX_PAYLOAD) {
        resetParser();
        continue;
      }
      s_rxExpected = (uint16_t)(sizeof(LinkHeader) + hdr.payloadLen);
    }

    if (s_rxExpected && s_rxLen >= s_rxExpected) {
      LinkHeader hdr;
      memcpy(&hdr, s_rx, sizeof(hdr));
      if (hdr.magic == LINK_MAGIC && hdr.version == LINK_VERSION &&
          hdr.payloadLen == (uint16_t)(s_rxExpected - sizeof(LinkHeader)) &&
          linkFrameCrc(&hdr, s_rx + sizeof(LinkHeader), hdr.payloadLen) ==
              hdr.crc) {
        const uint32_t now = millis();
        s_lastRxMs = now;
        s_heard = true;
        handleFrame(hdr, s_rx + sizeof(LinkHeader), now);
      }
      resetParser();
    }
  }
}

void sendBeacon(uint32_t now) {
  LinkBeacon beacon;
  beacon.uptimeMs = now;
  beacon.hmiVersion = HMI_LINK_VERSION;
  beacon.reserved = 0;
  const uint8_t flags = s_forceBeacon ? LINK_FLAG_PAIR : 0;
  sendFrame(LINK_BEACON, flags, s_seq++, &beacon, sizeof(beacon), 1);
  s_forceBeacon = false;
}

}  // namespace

/* ---- public API --------------------------------------------------------- */

void linkInit() {
  /* Serial is the USB-CDC console; Serial2 is the panel's UART2 wired to the
     Mega's Serial1 (TX1=19 / RX1=18) through a level shifter. */
  Serial2.begin(LINK_UART_BAUD, SERIAL_8N1, PIN_HMI_RX, PIN_HMI_TX);
  resetParser();

  s_seq = 1;
  s_lastRxMs = 0;  // nothing heard yet: the UI says offline until a frame
  s_heard = false;
  s_lastBeaconMs = 0;  // beacon on the first update pass
  s_forceBeacon = true;
  hmiSetConnected(false);

  char port[40];
  linkPortText(port, sizeof(port));
  Serial.printf("[HMI] controller link: %s\n", port);
}

void linkUpdate(uint32_t nowMs) {
  poll();

  if (s_lastBeaconMs == 0 ||
      (nowMs - s_lastBeaconMs) >= LINK_BEACON_PERIOD_MS) {
    s_lastBeaconMs = nowMs;
    sendBeacon(nowMs);
  }

  /* The controller drops heater authority on its own after LINK_TIMEOUT_MS of
     silence; the UI must stop pretending the numbers are live at the same
     moment. */
  hmiSetConnected(s_heard && (nowMs - s_lastRxMs) < LINK_TIMEOUT_MS);
}

bool linkSendCmd(uint8_t opcode, uint8_t a, int16_t b) {
  /* Before the first controller frame the cable may be wrong; reporting the
     failure is better than letting a screen claim it sent something. */
  if (s_lastRxMs == 0) return false;

  LinkCmd cmd;
  cmd.opcode = opcode;
  cmd.a = a;
  cmd.b = b;
  return sendFrame(LINK_CMD, 0, s_seq++, &cmd, sizeof(cmd), LINK_CMD_REPEATS);
}

void linkOpenPairing(uint32_t nowMs) {
  (void)nowMs;
  /* UART link restart: the controller clears its duplicate/ACK history and
     sends a fresh state frame immediately. There is no address to forget. */
  if (s_lastRxMs != 0) {
    linkSendCmd(OP_PAIR, HMI_PAIR_MAGIC, 0);
  }
  s_forceBeacon = true;
  s_lastBeaconMs = 0;  // beacon on the next update pass
}

bool linkPaired() { return s_heard; }
bool linkConfigured() { return true; }
uint32_t linkLastRxMs() { return s_lastRxMs; }

void linkPortText(char *out, size_t n) {
  if (out == nullptr || n == 0) return;
  snprintf(out, n, "UART2 %lu 8N1  RX%d/TX%d", (unsigned long)LINK_UART_BAUD,
           PIN_HMI_RX, PIN_HMI_TX);
}

/* ---- command wrappers --------------------------------------------------- */

bool hmiCmdStart() {
  /* b = setpoint degC*10, or LINK_SETPOINT_UNCHANGED to keep whatever the
     controller already has. */
  uint8_t profile = LINK_PROFILE_NONE;
  uint8_t mode = MODE_MANUAL;
  int16_t setpointC10 = 0;
  uint8_t duty = 0;
  hmiOperatorSnapshot(profile, mode, setpointC10, duty);
  const int16_t sp = (mode == MODE_AUTO) ? setpointC10 : LINK_SETPOINT_UNCHANGED;
  return linkSendCmd(OP_START, profile, sp);
}

bool hmiCmdHold() { return linkSendCmd(OP_HOLD, 0, 0); }
bool hmiCmdResume() { return linkSendCmd(OP_RESUME, 0, 0); }
bool hmiCmdCool() { return linkSendCmd(OP_COOL, 0, 0); }
bool hmiCmdEstop() { return linkSendCmd(OP_ESTOP, 0, 0); }
bool hmiCmdReset() { return linkSendCmd(OP_RESET, 0, 0); }
bool hmiCmdSetDuty(uint8_t pct) { return linkSendCmd(OP_SET_DUTY, pct, 0); }
bool hmiCmdSetMode(uint8_t mode) { return linkSendCmd(OP_SET_MODE, mode, 0); }
bool hmiCmdSelectProfile(uint8_t idx) {
  return linkSendCmd(OP_SELECT_PROFILE, idx, 0);
}
bool hmiCmdSetSetpointC10(int16_t c10) {
  return linkSendCmd(OP_SET_SETPOINT, 0, c10);
}
bool hmiCmdConfirmStage(uint8_t stage) {
  return linkSendCmd(OP_CONFIRM_STAGE, stage, 0);
}
bool hmiCmdConfirmEndpoint() { return linkSendCmd(OP_CONFIRM_ENDPOINT, 0, 0); }
bool hmiCmdSetMotor(uint8_t cmd, int16_t sps) {
  return linkSendCmd(OP_SET_MOTOR, cmd, sps);
}
