#include "HmiLink.h"

#include "CONF.h"
#include "PINS.h"

#include <stdlib.h>
#include <string.h>

/* Set to 0 once the link is trusted. These lines go to the Mega's USB service
   port, so they appear interleaved with the HostLink telemetry; a host parser
   ignores unknown text. */
#ifndef HMI_LINK_DEBUG
#define HMI_LINK_DEBUG 1
#endif

#if HMI_LINK_DEBUG
#define HMI_LOG(x) do { Serial.print(x); } while (0)
#define HMI_LOGLN(x) do { Serial.println(x); } while (0)
#else
#define HMI_LOG(x) do {} while (0)
#define HMI_LOGLN(x) do {} while (0)
#endif

namespace {

uint32_t s_txStates = 0;
uint32_t s_rxBeacons = 0;

/* Read comma-separated signed integers from a line, skipping the leading tag.
   Returns the number of values parsed. Extra text after maxOut values is left
   untouched (the caller does not need it for commands/beacons). */
bool readCsvLongs(const String &line, long *out, uint8_t maxOut, uint8_t &count) {
  count = 0;
  const char *p = line.c_str();
  while (*p != '\0' && *p != ',') p++;  // skip the tag
  while (*p == ',' && count < maxOut) {
    p++;
    char *end = nullptr;
    const long v = strtol(p, &end, 10);
    if (end == p) break;  // not a number: stop, do not trust the rest
    out[count++] = v;
    p = end;
  }
  return count > 0;
}

}  // namespace

bool HmiLink::begin() {
  /* Serial1 (UART1) is fixed to TX1 = 18 / RX1 = 19 on the Mega; no pin args
     on AVR. Cross-wires to the panel's UART2 header (see PINS.h). */
  Serial1.begin(HMI_BAUD);
  Serial1.setTimeout(HMI_LINE_TIMEOUT_MS);
#if HMI_LINK_DEBUG
  Serial.print(F("[HMI] Serial1 ASCII link up: 115200 8N1, TX1=18 RX1=19\n"));
#endif
  _heard = false;
  _lastRxMs = millis();
  _lastStateMs = 0;
  _lastCmdValid = false;
  _cmdPending = false;
  _reAck = false;
  _justPaired = false;
  return true;
}

// ---- receive path --------------------------------------------------------

void HmiLink::poll() {
  while (Serial1.available() > 0) {
    String line = Serial1.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) continue;  // idle CR/LF between frames
    handleLine(line);
  }
}

void HmiLink::handleLine(const String &line) {
  if (line.length() == 0) return;
  const char tag = line[0];

  if (tag == 'B') {
    /* Beacon: any valid beacon is proof of life. Ask for an immediate state
       frame so the panel fills its screen as soon as it starts listening. */
    s_rxBeacons++;
#if HMI_LINK_DEBUG
    if (!_heard || (s_rxBeacons % 20) == 0) {
      HMI_LOG(F("[HMI] RX beacon #"));
      HMI_LOGLN(s_rxBeacons);
    }
#endif
    _lastRxMs = millis();
    _heard = true;
    _justPaired = true;
    return;
  }

  if (tag != 'C') {
#if HMI_LINK_DEBUG
    HMI_LOG(F("[HMI] RX unknown line: "));
    HMI_LOGLN(line);
#endif
    return;  // only commands change controller state
  }

  long v[4];
  uint8_t n = 0;
  if (!readCsvLongs(line, v, 4, n) || n < 4) {
#if HMI_LINK_DEBUG
    HMI_LOG(F("[HMI] RX malformed C: "));
    HMI_LOGLN(line);
#endif
    return;
  }

  _lastRxMs = millis();
  _heard = true;

  LinkCmd cmd;
  cmd.opcode = (uint8_t)v[1];
  cmd.a = (uint8_t)v[2];
  cmd.b = (int16_t)v[3];
  const uint32_t seq = (uint32_t)v[0];

  if (_lastCmdValid && seq == _lastCmdSeq) {
    _reAck = true;  // duplicate of an applied command: re-ACK only
  } else {
    _cmd = cmd;
    _cmdSeq = seq;
    _cmdPending = true;
    _lastCmdSeq = seq;
    _lastCmdValid = true;
  }
#if HMI_LINK_DEBUG
  HMI_LOG(F("[HMI] RX C seq="));
  HMI_LOG(seq);
  HMI_LOG(F(" op="));
  HMI_LOG((unsigned)cmd.opcode);
  HMI_LOG(F(" a="));
  HMI_LOG((unsigned)cmd.a);
  HMI_LOG(F(" b="));
  HMI_LOGLN((int)cmd.b);
#endif
}

bool HmiLink::takeCommand(Command &out) {
  poll();
  if (!_cmdPending) return false;
  out.cmd = _cmd;
  out.seq = _cmdSeq;
  _cmdPending = false;
  return true;
}

void HmiLink::resendAckIfNeeded() {
  if (!_reAck) return;
  _reAck = false;
  if (!_lastCmdValid) return;

  Serial1.print(F("A,"));
  Serial1.print((unsigned long)_lastAck.cmdSeq);
  Serial1.print(',');
  Serial1.print(_lastAck.faults);
  Serial1.print(',');
  Serial1.print(_lastAck.result);
  Serial1.print(',');
  Serial1.print(_lastAck.opcode);
  Serial1.print(',');
  sendText(_lastAck.text);
  Serial1.println();
}

// ---- send path -----------------------------------------------------------

/* Print a C string on one line: CR/LF become spaces so a text field can never
   split the record. */
void HmiLink::sendText(const char *text) {
  if (text == nullptr) return;
  for (const char *p = text; *p != '\0'; p++) {
    Serial1.write((*p == '\r' || *p == '\n') ? ' ' : *p);
  }
}

void HmiLink::sendStateLine(const LinkState &st) {
  /* Field order is the wire contract shared with serial_link.cpp. Keep it in
     step with the parser on the panel: 32 integers, no text field. */
  Serial1.print(F("S,"));
  Serial1.print((unsigned long)st.uptimeMs);
  Serial1.print(',');
  Serial1.print((unsigned long)st.sessionMs);
  Serial1.print(',');
  Serial1.print(st.tempC10);
  Serial1.print(',');
  Serial1.print(st.rorCpm10);
  Serial1.print(',');
  Serial1.print(st.setpointC10);
  Serial1.print(',');
  Serial1.print(st.tempQuality);
  Serial1.print(',');
  Serial1.print(st.roastState);
  Serial1.print(',');
  Serial1.print(st.mode);
  Serial1.print(',');
  Serial1.print(st.stage);
  Serial1.print(',');
  Serial1.print(st.stageMethod);
  Serial1.print(',');
  Serial1.print(st.stageConfirmed);
  Serial1.print(',');
  Serial1.print(st.dutyCmd);
  Serial1.print(',');
  Serial1.print(st.dutyApp);
  Serial1.print(',');
  Serial1.print(st.drumPct);
  Serial1.print(',');
  Serial1.print(st.relayOn);
  Serial1.print(',');
  Serial1.print(st.profileIdx);
  Serial1.print(',');
  Serial1.print(st.endpointPending);
  Serial1.print(',');
  Serial1.print(st.faultsActive);
  Serial1.print(',');
  Serial1.print(st.faultsLatched);
  Serial1.print(',');
  Serial1.print((unsigned long)st.clearHz);
  Serial1.print(',');
  Serial1.print((long)st.gasOhmMilli);
  Serial1.print(',');
  Serial1.print(st.colorStatus);
  Serial1.print(',');
  Serial1.print(st.roastScore);
  Serial1.print(',');
  Serial1.print(st.dispenserOn);
  Serial1.print(',');
  Serial1.print(st.dispenserDir);
  Serial1.print(',');
  Serial1.print((unsigned long)st.redHz);
  Serial1.print(',');
  Serial1.print((unsigned long)st.greenHz);
  Serial1.print(',');
  Serial1.print((unsigned long)st.blueHz);
  Serial1.print(',');
  Serial1.print(st.humidityPct10);
  Serial1.print(',');
  Serial1.print(st.pressureHpa10);
  Serial1.print(',');
  Serial1.print(st.enoseTempC10);
  Serial1.print(',');
  Serial1.println(st.dispenserSpeedSps);
}

void HmiLink::service(uint32_t nowMs, const LinkState &state) {
  poll();

  /* Send telemetry even before a beacon is heard: the panel then fills its
     screen as soon as it starts listening, and a one-way wiring fault is
     visible instead of silent. Heater authority still needs a live beacon. */
  if (_justPaired || (nowMs - _lastStateMs) >= LINK_STATE_PERIOD_MS) {
    _justPaired = false;
    _lastStateMs = nowMs;
    sendStateLine(state);
    s_txStates++;
#if HMI_LINK_DEBUG
    if ((s_txStates % 4) == 1) {
      HMI_LOG(F("[HMI] TX S #"));
      HMI_LOG(s_txStates);
      HMI_LOG(F(" uptime="));
      HMI_LOG((unsigned long)state.uptimeMs);
      HMI_LOG(F(" tempC10="));
      HMI_LOGLN(state.tempC10);
    }
#endif
  }

  resendAckIfNeeded();
}

void HmiLink::openPairing(uint32_t nowMs) {
  (void)nowMs;
  /* A UART has no peer address to forget. Clear duplicate/ACK history so a
     fresh panel session is not mistaken for a repeat, and send state now. */
  _lastCmdValid = false;
  _lastCmdSeq = 0;
  _reAck = false;
  _justPaired = true;
}

void HmiLink::sendAck(uint32_t cmdSeq, uint8_t result, uint8_t opcode,
                      uint16_t faults, const char *text) {
  memset(&_lastAck, 0, sizeof(_lastAck));
  _lastAck.cmdSeq = cmdSeq;
  _lastAck.faults = faults;
  _lastAck.result = result;
  _lastAck.opcode = opcode;
  if (text != nullptr) {
    strncpy(_lastAck.text, text, sizeof(_lastAck.text) - 1);
  }

  Serial1.print(F("A,"));
  Serial1.print((unsigned long)_lastAck.cmdSeq);
  Serial1.print(',');
  Serial1.print(_lastAck.faults);
  Serial1.print(',');
  Serial1.print(_lastAck.result);
  Serial1.print(',');
  Serial1.print(_lastAck.opcode);
  Serial1.print(',');
  sendText(_lastAck.text);
  Serial1.println();
}

void HmiLink::sendCapture(const LinkCalCapture &cap) {
  Serial1.print(F("K,"));
  Serial1.print((unsigned long)cap.calSeq);
  Serial1.print(',');
  Serial1.print((unsigned)cap.profileIdx);
  Serial1.print(',');
  Serial1.print((unsigned)cap.stage);
  Serial1.print(',');
  Serial1.print((unsigned long)cap.sessionMs);
  Serial1.print(',');
  Serial1.print(cap.tempC10);
  Serial1.print(',');
  Serial1.print(cap.rorCpm10);
  Serial1.print(',');
  Serial1.print(cap.setpointC10);
  Serial1.print(',');
  Serial1.print((unsigned)cap.dutyPct);
  Serial1.print(',');
  Serial1.print((unsigned)cap.drumPct);
  Serial1.print(',');
  Serial1.print((unsigned long)cap.redHz);
  Serial1.print(',');
  Serial1.print((unsigned long)cap.greenHz);
  Serial1.print(',');
  Serial1.print((unsigned long)cap.blueHz);
  Serial1.print(',');
  Serial1.print((unsigned long)cap.clearHz);
  Serial1.print(',');
  Serial1.print((unsigned)cap.ratio1000);
  Serial1.print(',');
  Serial1.print((unsigned)cap.roastScore);
  Serial1.print(',');
  Serial1.print((unsigned)cap.colorStatus);
  Serial1.print(',');
  Serial1.print((long)cap.gasOhmMilli);
  Serial1.print(',');
  Serial1.print(cap.enoseTempC10);
  Serial1.print(',');
  Serial1.print(cap.humidityPct10);
  Serial1.print(',');
  Serial1.print(cap.pressureHpa10);
  Serial1.print(',');
  Serial1.print((unsigned)cap.enoseFlag);
  Serial1.print(',');
  Serial1.print((unsigned)cap.enoseWarmup);
  Serial1.print(',');
  Serial1.print((unsigned)cap.tempQuality);
  Serial1.print(',');
  Serial1.print((unsigned)cap.sampleCount);
  Serial1.print(',');
  Serial1.print((unsigned)cap.validFlags);
  Serial1.print(',');
  Serial1.println((unsigned)cap.reserved);
}

void HmiLink::sendEvent(uint8_t type, uint8_t a, uint8_t b, uint16_t value,
                        uint32_t sessionMs, const char *text) {
  LinkEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.sessionMs = sessionMs;
  ev.type = type;
  ev.a = a;
  ev.b = b;
  ev.value = value;
  if (text != nullptr) {
    strncpy(ev.text, text, sizeof(ev.text) - 1);
  }

  Serial1.print(F("V,"));
  Serial1.print((unsigned long)ev.sessionMs);
  Serial1.print(',');
  Serial1.print(ev.value);
  Serial1.print(',');
  Serial1.print(ev.type);
  Serial1.print(',');
  Serial1.print(ev.a);
  Serial1.print(',');
  Serial1.print(ev.b);
  Serial1.print(',');
  sendText(ev.text);
  Serial1.println();
}
