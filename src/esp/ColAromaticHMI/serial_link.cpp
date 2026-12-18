#include "serial_link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calibration_store.h"
#include "hmi_data.h"

namespace {

/* Set to 0 once the link is trusted. Debug output goes to the USB CDC console
   only; it is suppressed entirely when USB CDC On Boot is off, because then
   Serial is UART0 on the same GPIO43/44 as the panel link. */
#ifndef HMI_LINK_DEBUG
#define HMI_LINK_DEBUG 1
#endif

#if HMI_LINK_DEBUG && (!defined(ARDUINO_USB_CDC_ON_BOOT) || (ARDUINO_USB_CDC_ON_BOOT != 0))
#define LINK_LOG(...) do { if (Serial) Serial.printf(__VA_ARGS__); } while (0)
#else
#define LINK_LOG(...) do {} while (0)
#endif

uint32_t s_seq = 1;
uint32_t s_lastRxMs = 0;       // 0 = nothing heard since boot
bool s_heard = false;
uint32_t s_lastBeaconMs = 0;
bool s_forceBeacon = false;
uint32_t s_rxLines = 0;
uint32_t s_rxBytes = 0;
uint32_t s_stateLines = 0;
uint32_t s_badLines = 0;
uint32_t s_lastStatsMs = 0;
uint32_t s_lastCalSeq = 0;
uint32_t s_lastControllerUptime = 0;

/* Split "TAG,n,n,...,text" into signed integers and an optional text tail.
   The tag is skipped; text starts after the last parsed number. */
bool parseLine(const String &line, long *vals, uint8_t maxVals, uint8_t &count,
               String &text) {
  count = 0;
  text = "";
  const char *p = line.c_str();
  while (*p != '\0' && *p != ',') p++;  // skip the tag
  while (*p == ',' && count < maxVals) {
    p++;
    char *end = nullptr;
    const long v = strtol(p, &end, 10);
    if (end == p) break;  // malformed: stop, do not trust the rest
    vals[count++] = v;
    p = end;
  }
  if (*p == ',') {
    p++;
    text = String(p);
    text.trim();
  }
  return count > 0;
}

/* Returns true when the line was a recognised, complete controller message.
   Garbage and unknown tags are dropped without marking the link alive. */
bool handleLine(const String &line, uint32_t now) {
  if (line.length() == 0) return false;
  const char tag = line[0];

  if (tag == 'S') {
    long v[32];
    uint8_t n = 0;
    String text;
    if (!parseLine(line, v, 32, n, text) || n < 32) return false;

    LinkState st;
    memset(&st, 0, sizeof(st));
    st.uptimeMs = (uint32_t)v[0];
    st.sessionMs = (uint32_t)v[1];
    st.tempC10 = (int16_t)v[2];
    st.rorCpm10 = (int16_t)v[3];
    st.setpointC10 = (int16_t)v[4];
    st.tempQuality = (uint8_t)v[5];
    st.roastState = (uint8_t)v[6];
    st.mode = (uint8_t)v[7];
    st.stage = (uint8_t)v[8];
    st.stageMethod = (uint8_t)v[9];
    st.stageConfirmed = (uint8_t)v[10];
    st.dutyCmd = (uint8_t)v[11];
    st.dutyApp = (uint8_t)v[12];
    st.drumPct = (uint8_t)v[13];
    st.relayOn = (uint8_t)v[14];
    st.profileIdx = (uint8_t)v[15];
    st.endpointPending = (uint8_t)v[16];
    st.faultsActive = (uint16_t)v[17];
    st.faultsLatched = (uint16_t)v[18];
    st.clearHz = (uint32_t)v[19];
    st.gasOhmMilli = (int32_t)v[20];
    st.colorStatus = (uint8_t)v[21];
    st.roastScore = (uint8_t)v[22];
    st.dispenserOn = (uint8_t)v[23];
    st.dispenserDir = (uint8_t)v[24];
    st.redHz = (uint32_t)v[25];
    st.greenHz = (uint32_t)v[26];
    st.blueHz = (uint32_t)v[27];
    st.humidityPct10 = (int16_t)v[28];
    st.pressureHpa10 = (uint16_t)v[29];
    st.enoseTempC10 = (int16_t)v[30];
    st.dispenserSpeedSps = (int16_t)v[31];
    if (st.uptimeMs < s_lastControllerUptime) {
      /* Controller restarted: its calibration sequence restarted too. */
      s_lastCalSeq = 0;
    }
    s_lastControllerUptime = st.uptimeMs;
    hmiOnState(st, now);
    return true;
  }

  if (tag == 'A') {
    long v[4];
    uint8_t n = 0;
    String text;
    if (!parseLine(line, v, 4, n, text) || n < 4) return false;

    LinkAck ack;
    memset(&ack, 0, sizeof(ack));
    ack.cmdSeq = (uint32_t)v[0];
    ack.faults = (uint16_t)v[1];
    ack.result = (uint8_t)v[2];
    ack.opcode = (uint8_t)v[3];
    strncpy(ack.text, text.c_str(), sizeof(ack.text) - 1);
    hmiOnAck(ack, now);
    return true;
  }

  if (tag == 'K') {
    long v[32];
    uint8_t n = 0;
    String text;
    if (!parseLine(line, v, 32, n, text) || n < 26) return false;

    LinkCalCapture cap;
    memset(&cap, 0, sizeof(cap));
    cap.calSeq = (uint32_t)v[0];
    cap.profileIdx = (uint8_t)v[1];
    cap.stage = (uint8_t)v[2];
    cap.sessionMs = (uint32_t)v[3];
    cap.tempC10 = (int16_t)v[4];
    cap.rorCpm10 = (int16_t)v[5];
    cap.setpointC10 = (int16_t)v[6];
    cap.dutyPct = (uint8_t)v[7];
    cap.drumPct = (uint8_t)v[8];
    cap.redHz = (uint32_t)v[9];
    cap.greenHz = (uint32_t)v[10];
    cap.blueHz = (uint32_t)v[11];
    cap.clearHz = (uint32_t)v[12];
    cap.ratio1000 = (uint16_t)v[13];
    cap.roastScore = (uint8_t)v[14];
    cap.colorStatus = (uint8_t)v[15];
    cap.gasOhmMilli = (int32_t)v[16];
    cap.enoseTempC10 = (int16_t)v[17];
    cap.humidityPct10 = (int16_t)v[18];
    cap.pressureHpa10 = (uint16_t)v[19];
    cap.enoseFlag = (uint8_t)v[20];
    cap.enoseWarmup = (uint8_t)v[21];
    cap.tempQuality = (uint8_t)v[22];
    cap.sampleCount = (uint8_t)v[23];
    cap.validFlags = (uint8_t)v[24];
    cap.reserved = (uint8_t)v[25];

    if (cap.calSeq == s_lastCalSeq) return true;  // duplicate retransmit
    s_lastCalSeq = cap.calSeq;
    /* Persist first, then publish to the UI, so the LVGL task cannot reload
       the profile blob in the gap before this capture is in NVS. */
    calStoreAdd(cap);
    hmiOnCalCapture(cap, now);
    return true;
  }

  if (tag == 'V') {
    long v[5];
    uint8_t n = 0;
    String text;
    if (!parseLine(line, v, 5, n, text) || n < 5) return false;

    LinkEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.sessionMs = (uint32_t)v[0];
    ev.value = (uint16_t)v[1];
    ev.type = (uint8_t)v[2];
    ev.a = (uint8_t)v[3];
    ev.b = (uint8_t)v[4];
    strncpy(ev.text, text.c_str(), sizeof(ev.text) - 1);
    hmiOnEvent(ev, now);
    return true;
  }

  return false;
}

/* Drain the UART, one newline-terminated line at a time. */
void poll(uint32_t now) {
  while (HMI_UART.available() > 0) {
    String line = HMI_UART.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) continue;
    s_rxLines++;
    s_rxBytes += line.length() + 1;
    LINK_LOG("[LINK] RX %u: %.80s%s\n", (unsigned)line.length(), line.c_str(),
             line.length() > 80 ? "..." : "");
    if (handleLine(line, now)) {
      s_lastRxMs = now;
      s_heard = true;
      if (line[0] == 'S') s_stateLines++;
    } else {
      s_badLines++;
      LINK_LOG("[LINK] dropped line tag=%c\n", line.length() ? line[0] : '?');
    }
  }
}

void sendBeacon(uint32_t now) {
  HMI_UART.print(F("B,"));
  HMI_UART.print((unsigned long)now);
  HMI_UART.print(',');
  HMI_UART.println((unsigned)HMI_LINK_VERSION);
  s_forceBeacon = false;
}

}  // namespace

/* ---- public API --------------------------------------------------------- */

void linkInit() {
  /* UART2 routed to the "UART2" header (RX=GPIO44 / TX=GPIO43), the same
     configuration as the working reference sample. The USB console stays on
     the native USB CDC port ("USB CDC On Boot" enabled). */
  HMI_UART.begin(LINK_UART_BAUD, SERIAL_8N1, PIN_HMI_RX, PIN_HMI_TX);
  HMI_UART.setTimeout(HMI_LINE_TIMEOUT_MS);

  s_seq = 1;
  s_lastRxMs = 0;  // nothing heard yet: the UI says offline until a line
  s_heard = false;
  s_lastBeaconMs = 0;  // beacon on the first update pass
  s_forceBeacon = true;
  s_rxLines = 0;
  s_rxBytes = 0;
  s_stateLines = 0;
  s_badLines = 0;
  s_lastStatsMs = 0;
  s_lastCalSeq = 0;
  s_lastControllerUptime = 0;
  hmiSetConnected(false);

  char port[40];
  linkPortText(port, sizeof(port));
  Serial.printf("[HMI] controller link: %s\n", port);
  LINK_LOG("[LINK] waiting for controller S lines...\n");
}

void linkUpdate(uint32_t nowMs) {
  poll(nowMs);

  if (s_forceBeacon || s_lastBeaconMs == 0 ||
      (nowMs - s_lastBeaconMs) >= LINK_BEACON_PERIOD_MS) {
    s_lastBeaconMs = nowMs;
    sendBeacon(nowMs);
  }

  /* The controller drops heater authority on its own after LINK_TIMEOUT_MS of
     silence; the UI must stop pretending the numbers are live at the same
     moment. */
  const bool connected = s_heard && (nowMs - s_lastRxMs) < LINK_TIMEOUT_MS;
  hmiSetConnected(connected);

  if (s_lastStatsMs == 0 || (nowMs - s_lastStatsMs) >= 2000UL) {
    s_lastStatsMs = nowMs;
    const uint32_t age = s_heard ? (nowMs - s_lastRxMs) : 0;
    LINK_LOG("[LINK] lines=%lu bytes=%lu state=%lu bad=%lu heard=%d age=%lums connected=%d\n",
             (unsigned long)s_rxLines, (unsigned long)s_rxBytes,
             (unsigned long)s_stateLines, (unsigned long)s_badLines,
             s_heard ? 1 : 0, (unsigned long)age, connected ? 1 : 0);
  }
}

bool linkSendCmd(uint8_t opcode, uint8_t a, int16_t b) {
  /* Before the first controller line the cable may be wrong; reporting the
     failure is better than letting a screen claim it sent something. */
  if (s_lastRxMs == 0) return false;

  char line[40];
  snprintf(line, sizeof(line), "C,%lu,%u,%u,%d", (unsigned long)s_seq++,
           (unsigned)opcode, (unsigned)a, (int)b);
  LINK_LOG("[LINK] TX %s\n", line);
  for (uint8_t i = 0; i < LINK_CMD_REPEATS; i++) {
    HMI_UART.println(line);
  }
  return true;
}

void linkOpenPairing(uint32_t nowMs) {
  (void)nowMs;
  /* UART link restart: the controller clears its duplicate/ACK history and
     sends a fresh state line immediately. There is no address to forget. */
  if (s_lastRxMs != 0) {
    linkSendCmd(OP_PAIR, HMI_PAIR_MAGIC, 0);
  }
  s_forceBeacon = true;
  s_lastBeaconMs = 0;  // beacon on the next update pass
}

bool linkPaired() { return s_heard; }
bool linkConfigured() { return true; }
uint32_t linkLastRxMs() { return s_lastRxMs; }
uint32_t linkRxLines() { return s_rxLines; }
uint32_t linkRxBytes() { return s_rxBytes; }
uint32_t linkBadLines() { return s_badLines; }

void linkPortText(char *out, size_t n) {
  if (out == nullptr || n == 0) return;
  snprintf(out, n, "UART2 %lu 8N1 RX%d/TX%d", (unsigned long)LINK_UART_BAUD,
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
bool hmiCmdSetDispenser(uint8_t cmd, int16_t sps) {
  return linkSendCmd(OP_SET_DISPENSER, cmd, sps);
}
bool hmiCmdSetHeaterRelay(bool on) {
  return linkSendCmd(OP_SET_HEATER_RELAY, on ? 1 : 0, 0);
}
bool hmiCmdSetDrumRelay(bool on) {
  return linkSendCmd(OP_SET_DRUM_RELAY, on ? 1 : 0, 0);
}
bool hmiCmdCalColorDark() { return linkSendCmd(OP_CAL_COLOR_DARK, 0, 0); }
bool hmiCmdCalColorWhite() { return linkSendCmd(OP_CAL_COLOR_WHITE, 0, 0); }
bool hmiCmdCalBmeCheck() { return linkSendCmd(OP_CAL_BME_CHECK, 0, 0); }
bool hmiCmdCalCapture(uint8_t stage) {
  return linkSendCmd(OP_CAL_CAPTURE, stage, 0);
}
