#pragma once

#include <Arduino.h>

#include "LinkFrames.h"

/*
 * HmiLink — UART link to the HMI touch panel (Serial1 on the Mega).
 *
 * The link is plain ASCII, one newline-terminated line per message, so the
 * traffic can be watched with any serial terminal. There are no binary
 * headers, length fields or CRC bytes on the wire any more.
 *
 *   controller -> panel
 *     S,<32 numeric fields>      telemetry snapshot (see sendStateLine)
 *     A,<seq>,<faults>,<result>,<opcode>,<text>
 *     V,<sessionMs>,<value>,<type>,<a>,<b>,<text>
 *     K,<26 numeric fields>      roast-calibration capture (LinkCalCapture)
 *
 *   panel -> controller
 *     B,<uptimeMs>,<version>     proof-of-life beacon
 *     C,<seq>,<opcode>,<a>,<b>   operator command
 *
 * Reading uses Serial1.readStringUntil('\n'); writing uses println(), so each
 * message ends with CR/LF and the receiver trims it. A corrupt or unknown line
 * is ignored before it can change machine state, and an unknown line does not
 * refresh the watchdog.
 *
 * Wiring (Mega 2560, fixed hardware pins):
 *     Mega TX1 = 18  -> level shifter/divider -> panel RX  (GPIO44)
 *     Mega RX1 = 19  <- panel TX (GPIO43)       (3.3 V is enough for the Mega)
 *     GND common.
 *
 * Delivery
 *   Commands are repeated by the sender (LINK_CMD_REPEATS) with one sequence
 *   number and applied exactly once here. The last ACK is kept for a
 *   duplicate, so a lost ACK does not make the operator press twice.
 */
class HmiLink {
 public:
  struct Command {
    LinkCmd cmd;
    uint32_t seq = 0;
  };

  bool begin();
  void service(uint32_t nowMs, const LinkState &state);

  /* Pop one new command (each sequence number is returned exactly once). */
  bool takeCommand(Command &out);
  /* Re-send the last ACK when a duplicate command arrives. */
  void resendAckIfNeeded();

  void sendAck(uint32_t cmdSeq, uint8_t result, uint8_t opcode,
               uint16_t faults, const char *text);
  void sendEvent(uint8_t type, uint8_t a, uint8_t b, uint16_t value,
                 uint32_t sessionMs, const char *text);
  void sendCapture(const LinkCalCapture &cap);

  bool linkOk(uint32_t nowMs) const {
    return _heard && (nowMs - _lastRxMs) < LINK_TIMEOUT_MS;
  }
  /* True once a valid frame has been heard from the panel this boot. */
  bool paired() const { return _heard; }
  uint32_t lastRxMs() const { return _lastRxMs; }

  /* OP_PAIR on a UART: forget the duplicate/ACK history and send state now. */
  void openPairing(uint32_t nowMs);

 private:
  void poll();
  void handleLine(const String &line);
  void sendStateLine(const LinkState &state);
  void sendText(const char *text);

  bool _heard = false;
  uint32_t _lastRxMs = 0;
  uint32_t _lastStateMs = 0;
  bool _justPaired = false;

  /* pending incoming command (single slot: commands are rare and repeated) */
  bool _cmdPending = false;
  LinkCmd _cmd = {};
  uint32_t _cmdSeq = 0;

  /* last applied command, for duplicate re-ACK */
  uint32_t _lastCmdSeq = 0;
  bool _lastCmdValid = false;
  bool _reAck = false;

  LinkAck _lastAck = {};
};
