/*
 * serial_link.h — UART transport to the ColAromatic machine controller.
 *
 * The controller is an Arduino Mega 2560 and the cable is the pairing: the
 * frame format is the shared LinkFrames.h contract, sent over the panel's
 * Serial2 (UART2) at 115200 8N1. There is no MAC address, no radio and no
 * NVS peer to manage.
 *
 * Framing
 *   A UART delivers bytes, not packets. The receiver searches for
 *   LINK_MAGIC/LINK_VERSION, reads payloadLen, rejects anything larger than
 *   LINK_MAX_PAYLOAD, and only then applies the CRC16. A corrupt frame is
 *   dropped before it can change the panel state.
 *
 * Liveness
 *   The panel sends a LINK_BEACON every LINK_BEACON_PERIOD_MS; the controller
 *   answers with LINK_STATE frames. Silence from the controller for
 *   LINK_TIMEOUT_MS is shown as offline, matching the controller's own HMI
 *   watchdog (it removes heater authority at the same threshold).
 *
 * Wiring
 *   Mega TX1 (18, 5 V) -> level shifter/divider -> panel RX
 *   Mega RX1 (19)      <- panel TX (3.3 V is enough for the Mega)
 *   GND common. Do NOT connect the panel's 5 V supply to the Mega's 5 V rail.
 */

#ifndef SERIAL_LINK_H
#define SERIAL_LINK_H

#include <Arduino.h>

#include "LinkFrames.h"

/* Panel UART pins. Waveshare ESP32-S3-Touch-LCD-7 UART2 connector:
 * RX = GPIO44, TX = GPIO43.  These are wired to the Mega's Serial1
 * (TX1=19 / RX1=18) through a level shifter.  Override only if the
 * fitted harness rewires them. */
#ifndef PIN_HMI_RX
#define PIN_HMI_RX 44
#endif
#ifndef PIN_HMI_TX
#define PIN_HMI_TX 43
#endif

/* OP_PAIR argument the controller requires (CONF.h HMI_PAIR_MAGIC). */
#define HMI_PAIR_MAGIC 0x5A

/* Reported in the beacon; the controller does not act on it. */
#define HMI_LINK_VERSION 1

void linkInit();

/* Call from loop() on every pass: receives frames, sends the beacon at
 * LINK_BEACON_PERIOD_MS and updates the offline timeout. */
void linkUpdate(uint32_t nowMs);

/* Send one operator command. Repeated on the wire (LINK_CMD_REPEATS) with one
 * sequence number, so the controller applies it exactly once. Returns false
 * when no controller has been heard yet. */
bool linkSendCmd(uint8_t opcode, uint8_t a, int16_t b);

/* Convenience wrappers used by the screens. */
bool hmiCmdStart();
bool hmiCmdHold();
bool hmiCmdResume();
bool hmiCmdCool();
bool hmiCmdEstop();
bool hmiCmdReset();
bool hmiCmdSetDuty(uint8_t pct);
bool hmiCmdSetMode(uint8_t mode);
bool hmiCmdSelectProfile(uint8_t idx);
bool hmiCmdSetSetpointC10(int16_t c10);
bool hmiCmdConfirmStage(uint8_t stage);
bool hmiCmdConfirmEndpoint();
/* Drum motor while idle: cmd is LinkMotorCmd, sps 0 = firmware default. */
bool hmiCmdSetMotor(uint8_t cmd, int16_t sps);

/* OP_PAIR: ask the controller to restart the link and send a fresh state
 * frame. On a UART there is no peer address to forget. */
void linkOpenPairing(uint32_t nowMs);

/* True once a valid controller frame has been heard this boot. */
bool linkPaired();
bool linkConfigured();          // point-to-point link is always "configured"
uint32_t linkLastRxMs();

/* Human-readable transport description for the diagnostics/boot screens. */
void linkPortText(char *out, size_t n);

#endif  // SERIAL_LINK_H
