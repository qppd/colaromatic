#pragma once

#include <stdint.h>
#include <stddef.h>

/*
 * LinkFrames — shared contract between the machine controller
 * (src/arduino/ColAromaticMainController, Arduino Mega 2560) and the HMI
 * touch panel (src/esp/ColAromaticHMI, Waveshare ESP32-S3-Touch-LCD-7,
 * 7" 800x480 capacitive).
 *
 * SINGLE SOURCE OF TRUTH for the panel protocol. This file is copied
 * verbatim into both sketch folders (Arduino IDE only compiles files inside
 * the sketch folder). Keep the two copies byte-identical.
 *
 * Transport: 115200 baud, 8N1, newline-terminated ASCII lines. The Mega uses
 * Serial1 (TX1 = 18 / RX1 = 19); the panel uses Serial2 (UART2) on its "UART2"
 * header, GPIO43 (TX) / GPIO44 (RX), as in the working reference sample. Each
 * side reads with readStringUntil('\n') and writes with println(). The structs
 * below are the in-memory snapshot format only — they are no longer copied
 * onto the wire.
 *
 * Wire format (one record per line, fields separated by commas)
 *
 *   controller -> panel
 *     S,<32 integers>                     telemetry, every LINK_STATE_PERIOD_MS
 *     A,<seq>,<faults>,<result>,<opcode>,<text>
 *     V,<sessionMs>,<value>,<type>,<a>,<b>,<text>
 *     K,<26 integers>                     roast-calibration capture snapshot
 *
 *   panel -> controller
 *     B,<uptimeMs>,<hmiVersion>           proof-of-life beacon
 *     C,<seq>,<opcode>,<a>,<b>            command, applied once per sequence
 *
 * The S record field order is the order of the LinkState members below:
 *   uptimeMs, sessionMs, tempC10, rorCpm10, setpointC10, tempQuality,
 *   roastState, mode, stage, stageMethod, stageConfirmed, dutyCmd, dutyApp,
 *   drumPct, relayOn, profileIdx, endpointPending, faultsActive,
 *   faultsLatched, clearHz, gasOhmMilli, colorStatus, roastScore, dispenserOn,
 *   dispenserDir, redHz, greenHz, blueHz, humidityPct10, pressureHpa10,
 *   enoseTempC10, dispenserSpeedSps
 * Change that order only if both serial_link.cpp (panel) and HmiLink.cpp
 * (controller) are changed in the same commit.
 *
 * A text field is always last, so it may contain spaces but not CR/LF.
 */

/* Timing contract (both sides). A sender that misses LINK_TIMEOUT_MS of
   records from its peer must declare the link lost. The controller reacts to
   HMI silence by removing heater authority (see docs/05). */
#define LINK_BEACON_PERIOD_MS  500u   // HMI -> controller alive beacon
#define LINK_STATE_PERIOD_MS   500u   // controller -> HMI telemetry
#define LINK_TIMEOUT_MS        5000u  // 10 missed records = link lost
#define LINK_CMD_REPEATS       3u     // each command sent 3x, applied once
#define LINK_PAIR_WINDOW_MS    60000u // link restart window after boot / demand

/* UART line settings, shared so a wiring note cannot drift from the code. */
#define LINK_UART_BAUD         115200u

/* ---- Beacon: HMI -> controller ---------------------------------------- */
struct __attribute__((packed)) LinkBeacon {
  uint32_t uptimeMs;
  uint16_t hmiVersion;
  uint16_t reserved;
};

/* ---- State: controller -> HMI ----------------------------------------- */
struct __attribute__((packed)) LinkState {
  uint32_t uptimeMs;
  uint32_t sessionMs;      // roast elapsed milliseconds (0 when idle)
  int16_t tempC10;         // degC * 10, INT16_MIN when unavailable
  int16_t rorCpm10;        // degC/min * 10, INT16_MIN when unavailable
  int16_t setpointC10;     // current target degC * 10 (manual or trajectory)
  uint8_t tempQuality;     // LinkTempQuality
  uint8_t roastState;      // LinkRoastState
  uint8_t mode;            // LinkMode
  uint8_t stage;           // LinkStage
  uint8_t stageMethod;     // LinkStageMethod
  uint8_t stageConfirmed;  // 1 = operator confirmed, 0 = estimated
  uint8_t dutyCmd;         // requested duty %
  uint8_t dutyApp;         // applied (shaped) duty %
  uint8_t drumPct;        // D8 roasting drum DC-motor relay: 0 = off, 100 = on
  uint8_t relayOn;         // 1 = heater output currently energised
  uint8_t profileIdx;      // selected profile (0xFF = none)
  uint8_t endpointPending; // 1 = controller waits for operator confirmation
  uint16_t faultsActive;   // LinkFaultBit mask, currently active
  uint16_t faultsLatched;  // LinkFaultBit mask, latched until reset
  uint32_t clearHz;        // TCS3200 clear channel (raw, uncalibrated)
  int32_t gasOhmMilli;     // BME688 gas resistance mOhm, INT32_MIN = n/a
  uint8_t colorStatus;     // LinkColorStatus (calibration state, informational)
  uint8_t roastScore;      // 0 = charred .. 100 = raw green bean, 0xFF = n/a
  uint8_t dispenserOn;     // TB6600/NEMA17 bean dispenser energised (1) / stopped (0)
  uint8_t dispenserDir;    // 1 = dispense direction (single-direction)
  uint32_t redHz;          // TCS3200 red channel (raw, uncalibrated)
  uint32_t greenHz;        // TCS3200 green channel
  uint32_t blueHz;         // TCS3200 blue channel
  int16_t humidityPct10;   // BME688 RH * 10, INT16_MIN = n/a
  uint16_t pressureHpa10;  // BME688 pressure hPa * 10, 0 = n/a
  int16_t enoseTempC10;    // BME688 sensor temperature * 10, INT16_MIN = n/a
  int16_t dispenserSpeedSps; // commanded dispenser speed, steps/s (signed)
  uint16_t reserved1;
};

/* ---- Command: HMI -> controller --------------------------------------- */
struct __attribute__((packed)) LinkCmd {
  uint8_t opcode;  // LinkOpcode
  uint8_t a;       // argument 0 (duty %, profile index, mode, stage, motor)
  int16_t b;       // argument 1 (setpoint degC * 10, motor speed/dir)
};

enum LinkOpcode : uint8_t {
  OP_START = 1,           // a=profile idx (0xFF none), b=setpoint*10 (0x8000 unused)
  OP_HOLD = 2,            // heater to 0 %, monitoring and drum relay continue
  OP_RESUME = 3,          // leave hold
  OP_COOL = 4,            // stop the roast and start cooling
  OP_ESTOP = 5,           // software emergency stop (latched)
  OP_RESET = 6,           // clear latched faults (refused while hot / E-stop held)
  OP_SET_DUTY = 7,        // a = manual duty %
  OP_SET_MODE = 8,        // a = LinkMode
  OP_SELECT_PROFILE = 9,  // a = profile index (valid when idle)
  OP_CONFIRM_STAGE = 10,  // a = LinkStage to confirm forward
  OP_CONFIRM_ENDPOINT = 11, // operator accepts a pending endpoint -> cooling
  OP_SET_SETPOINT = 12,   // b = manual/auto setpoint degC * 10
  OP_SET_FAN = 13,        // legacy alias: a = D8 roasting drum relay % (non-zero = on)
  OP_PAIR = 14,           // restart the UART link (a = magic 0x5A)
  OP_SET_DISPENSER = 15,  // a: 0 = stop, 1 = run (2 = reverse, unsupported)
                          // b: speed steps/s (0 = use the firmware default)
  OP_CAL_COLOR_DARK = 16,   // idle only: capture TCS3200 dark reference
  OP_CAL_COLOR_WHITE = 17,  // idle only: capture TCS3200 bright reference
  OP_CAL_BME_CHECK = 18,    // report BME688 readiness / validity
  OP_CAL_CAPTURE = 19,      // a = LinkStage to capture while roasting
  OP_SET_HEATER_RELAY = 20, // idle only: a = 0/1 manual heater SSR output
  OP_SET_DRUM_RELAY = 21,   // idle only: a = 0/1 manual D8 roasting drum relay
};

/* Roast-calibration capture, sent as the K ASCII record after OP_CAL_CAPTURE.
   Field order on the wire:
   calSeq, profileIdx, stage, sessionMs, tempC10, rorCpm10, setpointC10,
   dutyPct, drumPct, redHz, greenHz, blueHz, clearHz, ratio1000, roastScore,
   colorStatus, gasOhmMilli, enoseTempC10, humidityPct10, pressureHpa10,
   enoseFlag, enoseWarmup, tempQuality, sampleCount, validFlags, reserved */
struct LinkCalCapture {
  uint32_t calSeq;
  uint32_t sessionMs;
  uint8_t profileIdx;
  uint8_t stage;
  int16_t tempC10;
  int16_t rorCpm10;
  int16_t setpointC10;
  uint8_t dutyPct;
  uint8_t drumPct;
  uint32_t redHz;
  uint32_t greenHz;
  uint32_t blueHz;
  uint32_t clearHz;
  uint16_t ratio1000;      // red / (red+green+blue) * 1000
  uint8_t roastScore;
  uint8_t colorStatus;
  int32_t gasOhmMilli;
  int16_t enoseTempC10;
  int16_t humidityPct10;
  uint16_t pressureHpa10;
  uint8_t enoseFlag;
  uint8_t enoseWarmup;
  uint8_t tempQuality;
  uint8_t sampleCount;
  uint8_t validFlags;      // bit0 temp, bit1 colour, bit2 BME, bit3 warmup
  uint8_t reserved;
};

#define CAL_VALID_TEMP   (1u << 0)
#define CAL_VALID_COLOR  (1u << 1)
#define CAL_VALID_BME    (1u << 2)
#define CAL_VALID_WARMUP (1u << 3)

/* ---- Ack: controller -> HMI ------------------------------------------- */
struct __attribute__((packed)) LinkAck {
  uint32_t cmdSeq;   // seq of the command being acknowledged
  uint16_t faults;   // LinkFaultBit mask at the time of the ack
  uint8_t result;    // LinkAckResult
  uint8_t opcode;    // echoed opcode
  char text[24];     // human-readable refusal reason, NUL padded
};

enum LinkAckResult : uint8_t {
  ACK_OK = 0,
  ACK_GATING = 1,    // refused: safety fault, latch, probe or link gate
  ACK_STATE = 2,     // refused in the current roast state (or reset refused)
  ACK_ARG = 3,       // argument out of range
  ACK_PROFILE = 4,   // unknown profile index
};

/* ---- Event: controller -> HMI (volatile panel log; nothing is stored) --- */
struct __attribute__((packed)) LinkEvent {
  uint32_t sessionMs;  // roast elapsed when it happened (0 if idle)
  uint16_t value;      // event-specific numeric evidence
  uint16_t reserved;
  uint8_t type;        // LinkEventType
  uint8_t a;
  uint8_t b;
  uint8_t reserved1;
  char text[28];       // stage name / fault code / reason, NUL padded
};

enum LinkEventType : uint8_t {
  EV_STAGE_CHANGE = 1,
  EV_FAULT_TRIP = 2,
  EV_COOLING_START = 3,
  EV_SESSION_END = 4,
  EV_ENDPOINT_PENDING = 5,
  EV_CRACK = 6,
  EV_SESSION_START = 7,
  EV_ROAST_HEARTBEAT = 8,      // periodic row for the panel's volatile log
  EV_COOLING_UNVERIFIED = 9,   // cooling ended without a verified reading
  EV_HEATER_COMMAND = 10,      // applied duty changed by >= 5 %
  EV_DISPENSER = 11,           // bean dispenser motor started/stopped
  EV_CAL_CAPTURE = 12,         // roast-calibration stage captured
  EV_DRUM_RELAY = 13,          // manual roasting drum relay toggled
};

/* ---- Shared enums ------------------------------------------------------ */
enum LinkStage : uint8_t {
  STAGE_CHARGE = 0,
  STAGE_TURNING_POINT = 1,
  STAGE_COLOR_CHANGE = 2,
  STAGE_FIRST_CRACK = 3,
  STAGE_MEDIUM_ROAST = 4,
  STAGE_SECOND_CRACK = 5,
  STAGE_DARK_ROAST = 6,
  STAGE_DONE = 7,
};

enum LinkStageMethod : uint8_t {
  METHOD_OPERATOR = 0,
  METHOD_TEMP_MINIMUM = 1,
  METHOD_COLOR_TREND = 2,
  METHOD_PROFILE_ENDPOINT = 3,
  METHOD_ACOUSTIC = 4,
  METHOD_SESSION = 5,
  METHOD_TIMER = 6,  // profile/species timer schedule (demo roast mode)
};

enum LinkRoastState : uint8_t {
  ROAST_IDLE = 0,
  ROAST_RUNNING = 1,
  ROAST_HOLD = 2,
  ROAST_COOLING = 3,
  ROAST_DONE = 4,
};

enum LinkMode : uint8_t {
  MODE_MANUAL = 0,
  MODE_AUTO = 1,
};

enum LinkTempQuality : uint8_t {
  TEMP_OK = 0,
  TEMP_DEGRADED = 1,
  TEMP_INVALID = 2,
  TEMP_STALE = 3,
};

enum LinkColorStatus : uint8_t {
  COLOR_UNCALIBRATED = 0,
  COLOR_PROVISIONAL = 1,
  COLOR_VALIDATED = 2,
  COLOR_INVALID = 3,
};

enum LinkMotorState : uint8_t {
  MOTOR_OFF = 0,
  MOTOR_FORWARD = 1,
  MOTOR_REVERSE = 2,
};

/* Dispenser command argument (LinkCmd.a for OP_SET_DISPENSER). */
enum LinkMotorCmd : uint8_t {
  MOTOR_CMD_STOP = 0,
  MOTOR_CMD_FORWARD = 1,
  MOTOR_CMD_REVERSE = 2,  // legacy: dispenser is single-direction, rejected
};

/* Fault mask shared with the panel (docs/01 section K). */
enum LinkFaultBit : uint16_t {
  F_TEMP_INVALID  = 1u << 0,
  F_TEMP_STALE    = 1u << 1,
  F_OVER_TEMP     = 1u << 2,  // process limit (GenConfig GEN_MAX_TEMP_C), latched
  F_LOCAL_OVERTEMP= 1u << 3,  // firmware backstop (CONF.h LOCAL_MAX_TEMP_C)
  F_ROR_RUNAWAY   = 1u << 4,
  F_ESTOP         = 1u << 5,
  F_HMI_LINK_LOST = 1u << 6,
  F_ENOSE_HOT     = 1u << 7,  // warning only
  F_HOST_TIMEOUT  = 1u << 8,  // serial service link watchdog
  F_MOTOR         = 1u << 9,  // dispenser motor driver fault / not configured
};

/* Profile index sentinel: no profile selected. */
#define LINK_PROFILE_NONE 0xFFu
#define LINK_SETPOINT_UNCHANGED ((int16_t)0x8000)
#define LINK_ROAST_SCORE_NA 0xFFu
