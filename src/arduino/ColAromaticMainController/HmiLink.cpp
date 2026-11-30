#include "HmiLink.h"

#include "CONF.h"
#include "PINS.h"

#include <string.h>

bool HmiLink::begin() {
  /* Serial1 (UART1) is fixed to TX1=19 / RX1=18 on the Mega; no pin args on
     AVR. Cross-wires to the panel's UART2 (see PINS.h HMI link block). */
  Serial1.begin(HMI_BAUD);
  resetParser();
  _heard = false;
  _lastRxMs = millis();
  _lastCmdValid = false;
  _cmdPending = false;
  return true;
}

// ---- receive path --------------------------------------------------------

void HmiLink::resetParser() {
  _rxLen = 0;
  _rxExpected = 0;
}

void HmiLink::poll() {
  while (Serial1.available() > 0) {
    const uint8_t b = (uint8_t)Serial1.read();

    if (_rxLen == 0 && b != LINK_MAGIC) {
      continue;  // idle noise between frames
    }
    if (_rxLen >= sizeof(_rx)) {
      resetParser();
    }

    _rx[_rxLen++] = b;

    if (_rxLen == 2 && _rx[1] != LINK_VERSION) {
      /* Not a frame: restart, but keep this byte if it is itself a magic. */
      resetParser();
      if (b == LINK_MAGIC) {
        _rx[0] = b;
        _rxLen = 1;
      }
      continue;
    }

    if (!_rxExpected && _rxLen == sizeof(LinkHeader)) {
      LinkHeader hdr;
      memcpy(&hdr, _rx, sizeof(hdr));
      if (hdr.payloadLen > LINK_MAX_PAYLOAD) {
        resetParser();
        continue;
      }
      _rxExpected = (uint16_t)(sizeof(LinkHeader) + hdr.payloadLen);
    }

    if (_rxExpected && _rxLen >= _rxExpected) {
      LinkHeader hdr;
      memcpy(&hdr, _rx, sizeof(hdr));
      if (hdr.magic == LINK_MAGIC && hdr.version == LINK_VERSION &&
          hdr.payloadLen == (uint16_t)(_rxExpected - sizeof(LinkHeader)) &&
          linkFrameCrc(&hdr, _rx + sizeof(LinkHeader), hdr.payloadLen) == hdr.crc) {
        _lastRxMs = millis();
        _heard = true;
        handleFrame(hdr, _rx + sizeof(LinkHeader));
      }
      resetParser();
    }
  }
}

void HmiLink::handleFrame(const LinkHeader &hdr, const uint8_t *payload) {
  switch (hdr.kind) {
    case LINK_BEACON:
      /* Any valid frame is proof of life; the beacon carries no state. Ask
         for an immediate state frame so the panel fills its screen at once. */
      _justPaired = true;
      return;

    case LINK_CMD: {
      if (hdr.payloadLen < sizeof(LinkCmd)) return;
      LinkCmd cmd;
      memcpy(&cmd, payload, sizeof(cmd));
      if (_lastCmdValid && hdr.seq == _lastCmdSeq) {
        _reAck = true;  // duplicate of an applied command: re-ACK only
      } else {
        _cmd = cmd;
        _cmdSeq = hdr.seq;
        _cmdPending = true;
        _lastCmdSeq = hdr.seq;
        _lastCmdValid = true;
      }
      return;
    }

    default:
      return;  // state/ack/event are controller-bound
  }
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
  if (_lastCmdValid) {
    sendFrame(LINK_ACK, 0, _seq++, &_lastAck, sizeof(_lastAck), 1);
  }
}

// ---- send path -----------------------------------------------------------

bool HmiLink::sendFrame(uint8_t kind, uint8_t flags, uint32_t seq,
                        const void *payload, uint16_t len, uint8_t repeat) {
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
    Serial1.write(buf, total);
  }
  return true;
}

void HmiLink::service(uint32_t nowMs, const LinkState &state) {
  poll();

  if (_heard &&
      (_justPaired || (nowMs - _lastStateMs) >= LINK_STATE_PERIOD_MS)) {
    _justPaired = false;
    _lastStateMs = nowMs;
    sendFrame(LINK_STATE, 0, _seq++, &state, sizeof(state), 1);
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
  /* The UART is reliable enough that one copy is enough; repeating would
     double the command traffic on a 115200 link. */
  sendFrame(LINK_ACK, 0, _seq++, &_lastAck, sizeof(_lastAck), 1);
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
  sendFrame(LINK_EVENT, 0, _seq++, &ev, sizeof(ev), 1);
}
