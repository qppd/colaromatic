/*
 * serial_link.h — ASCII UART transport to the ColAromatic machine controller.
 *
 * The controller is an Arduino Mega 2560 and the cable is the pairing. The
 * link is newline-terminated plain text, read with readStringUntil('\n') and
 * written with println(), so a serial terminal can watch it directly.
 *
 *   controller -> panel
 *     S,<32 numeric fields>      telemetry (parsed into LinkState)
 *     A,<seq>,<faults>,<result>,<opcode>,<text>
 *     V,<sessionMs>,<value>,<type>,<a>,<b>,<text>
 *     K,<26 numeric fields>      roast-calibration capture snapshot
 *
 *   panel -> controller
 *     B,<uptimeMs>,<version>     proof-of-life beacon (every 500 ms)
 *     C,<seq>,<opcode>,<a>,<b>   operator command (sent 3x, applied once)
 *
 * Hardware (Waveshare ESP32-S3-Touch-LCD-7, 7" 800x480)
 *   This is the same transport as the working reference sample
 *   (reference/sample/uart_link_test_*): the UART2 peripheral is routed to the
 *   "UART2" header pins through the ESP32-S3 GPIO matrix.
 *     panel UART2 RX = GPIO44  <- Mega TX1 (18) through a level shifter
 *     panel UART2 TX = GPIO43  -> Mega RX1 (19)
 *     GND common.
 *   The on-board UART selector switch must be on the UART2 position.
 *   GPIO43/44 are also the default UART0 pins, so keep the USB console on the
 *   native USB port: set Arduino IDE Tools -> USB CDC On Boot = Enabled.
 *   Do not use Serial0/UART0 for the link; UART0 is the ROM/CH343 console.
 *
 * Liveness
 *   The panel sends a beacon every LINK_BEACON_PERIOD_MS; the controller
 *   answers with S lines. Silence from the controller for LINK_TIMEOUT_MS is
 *   shown as offline, matching the controller's own HMI watchdog.
 */

#ifndef SERIAL_LINK_H
#define SERIAL_LINK_H

#include <Arduino.h>

#include "LinkFrames.h"

/* Panel UART pins. Waveshare ESP32-S3-Touch-LCD-7 UART2 header:
 * RX = GPIO44, TX = GPIO43. UART2 is routed to these GPIOs exactly as in the
 * working reference sample. Override only if the fitted harness rewires them. */
#ifndef PIN_HMI_RX
#define PIN_HMI_RX 44
#endif
#ifndef PIN_HMI_TX
#define PIN_HMI_TX 43
#endif

/* UART2 peripheral on the header pins (proven by the reference sample). The
   USB console must stay on the native USB CDC port: if "USB CDC On Boot" is
   disabled, Serial becomes UART0 on the same GPIO43/44 and corrupts the link. */
#ifndef HMI_UART
#define HMI_UART Serial2
#endif

/* readStringUntil('\n') bound. A state line is well under 200 bytes, which is
   ~18 ms at 115200 baud; 50 ms leaves room for a slow sender. */
#ifndef HMI_LINE_TIMEOUT_MS
#define HMI_LINE_TIMEOUT_MS 50
#endif

#if defined(ARDUINO_USB_CDC_ON_BOOT) && (ARDUINO_USB_CDC_ON_BOOT == 0)
#warning "Set Tools > USB CDC On Boot = Enabled: Serial (UART0) shares GPIO43/44 with the panel link."
#endif

/* OP_PAIR argument the controller requires (CONF.h HMI_PAIR_MAGIC). */
#define HMI_PAIR_MAGIC 0x5A

/* Reported in the beacon; the controller does not act on it. */
#define HMI_LINK_VERSION 1

void linkInit();

/* Call from loop() on every pass: receives lines, sends the beacon at
 * LINK_BEACON_PERIOD_MS and updates the offline timeout. */
void linkUpdate(uint32_t nowMs);

/* Send one operator command, repeated on the wire (LINK_CMD_REPEATS) with one
 * sequence number, so the controller applies it exactly once. Returns false
 * when no controller has been heard yet. */
bool linkSendCmd(uint8_t opcode, uint8_t a, int16_t b);

/* Convenience wrappers used by the screens. */
bool hmiCmdStart();
bool hmiCmdHold();
bool hmiCmdResume();
bool hmiCmdCool();
bool hmiCmdReset();
bool hmiCmdSetDuty(uint8_t pct);
bool hmiCmdSetMode(uint8_t mode);
bool hmiCmdSelectProfile(uint8_t idx);
bool hmiCmdSetSetpointC10(int16_t c10);
bool hmiCmdConfirmStage(uint8_t stage);
bool hmiCmdConfirmEndpoint();
/* TB6600/NEMA17 bean dispenser while idle/done: cmd is LinkMotorCmd,
   sps 0 = firmware default. The controller refuses it during a live roast. */
bool hmiCmdSetDispenser(uint8_t cmd, int16_t sps);
/* Manual idle-only relay controls: heater SSR and active-low D8 drum relay. */
bool hmiCmdSetHeaterRelay(bool on);
bool hmiCmdSetDrumRelay(bool on);

/* Roast-calibration commands and TCS3200 hardware baseline. */
bool hmiCmdCalColorDark();
bool hmiCmdCalColorWhite();
bool hmiCmdCalBmeCheck();
bool hmiCmdCalCapture(uint8_t stage);

/* OP_PAIR: ask the controller to restart the link and send a fresh state
 * frame. On a UART there is no peer address to forget. */
void linkOpenPairing(uint32_t nowMs);

/* True once a valid controller line has been heard this boot. */
bool linkPaired();
bool linkConfigured();          // point-to-point link is always "configured"
uint32_t linkLastRxMs();

/* Raw line counters for the diagnostics screen: they distinguish "no bytes at
 * all" (wiring / UART settings) from "bytes but nothing parsed" (protocol). */
uint32_t linkRxLines();
uint32_t linkRxBytes();
uint32_t linkBadLines();

/* Human-readable transport description for the diagnostics/boot screens. */
void linkPortText(char *out, size_t n);

#endif  // SERIAL_LINK_H
