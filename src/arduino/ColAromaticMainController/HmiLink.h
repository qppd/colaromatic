#pragma once

#include <Arduino.h>

#include "LinkFrames.h"

/*
 * HmiLink — UART link to the HMI touch panel (Serial1 on the Mega).
 *
 * The old ESP-NOW transport was addressed by MAC and needed pairing. A UART
 * is point-to-point, so the cable is the pairing: the panel beacons every
 * LINK_BEACON_PERIOD_MS and the controller answers with state. Silence from
 * the panel for LINK_TIMEOUT_MS removes heater authority, exactly as before.
 *
 * Framing
 *   A UART delivers bytes, not packets. The parser searches for
 *   LINK_MAGIC/LINK_VERSION, reads payloadLen, rejects anything larger than
 *   LINK_MAX_PAYLOAD, and only then applies the CRC16. A corrupt frame is
 *   dropped before it can change machine state.
 *
 * Delivery
 *   Commands are repeated by the sender (LINK_CMD_REPEATS) and applied
 *   exactly once here. The last ACK is kept for a duplicate, so a lost ACK
 *   does not make the operator press twice.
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
  void handleFrame(const LinkHeader &hdr, const uint8_t *payload);
  void resetParser();
  bool sendFrame(uint8_t kind, uint8_t flags, uint32_t seq,
                 const void *payload, uint16_t len, uint8_t repeat);

  uint8_t _rx[sizeof(LinkHeader) + LINK_MAX_PAYLOAD];
  uint16_t _rxLen = 0;
  uint16_t _rxExpected = 0;

  bool _heard = false;
  uint32_t _lastRxMs = 0;
  uint32_t _lastStateMs = 0;
  uint32_t _seq = 1;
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
