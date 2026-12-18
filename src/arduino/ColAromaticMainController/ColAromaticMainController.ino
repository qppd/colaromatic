/*
 * ColAromatic — Arduino Mega 2560 machine controller (PROVISIONAL FIRMWARE)
 *
 * Arduino IDE sketch. The machine runs standalone: the roast control loop,
 * safety supervisor and session recording run on THIS board, and the operator
 * talks to it from the HMI touch panel over a UART (Serial1, 115200 8N1).
 * There is no PC in the machine (docs/02_architecture.md). The USB serial
 * link is kept as a service/bench port only.
 *
 *   ColAromaticMainController.ino  this file — setup()/loop() orchestration
 *   PINS.h            every GPIO assignment (single source of truth)
 *   CONF.h            firmware-only timing/threshold constants
 *   GenConfig.h       generated/hand-maintained process limits
 *   GenFuzzy.h        fuzzy controller tables
 *   GenProfiles.h     the 12 bean/roast-level profiles
 *   HeaterSafety.*    heater + roasting-drum relay outputs, E-stop, watchdogs
 *   ActuatorOutput.*  one digital output with configurable active level
 *   Tb6600Nema17.*    TB6600 driver + NEMA17 bean dispenser motor
 *   RoastControl.*    session states, RoR, stages, endpoint, duty shaping
 *   Fuzzy.*           Mamdani inference (same algorithm as the host tooling)
 *   ColorSetpoint.*   fuzzy colour error -> temperature setpoint (outer loop)
 *   Pid.*             PID temperature -> heater duty (inner loop)
 *   HmiLink.*         UART link to the touch panel (LinkFrames.h)
 *   HostLink.*        the ASCII serial protocol (docs/05_serial_protocol.md)
 *   ThermocoupleSensor.*  MAX6675 K-type probe (hardware SPI)
 *   ColorSensor.*     TCS3200 light-to-frequency
 *   EnoseSensor.*     BME688 gas sensor (hardware I2C)
 *   AcousticSensor.*  envelope microphone / crack detection
 *
 * SAFETY NOTES — read before energising anything
 *  - This firmware is NOT the independent protection required for the heater
 *    circuit (REQ-SAFE-001). A separately wired thermal cutoff or mechanical
 *    thermostat must remove heater power without the Mega.
 *  - Every interlock is evaluated on every loop pass: an invalid thermocouple,
 *    a stale reading, an E-stop, over-temperature, an RoR runaway or silence
 *    from BOTH links removes heater power within one pass.
 *  - A trip clears the duty request as well as the output, so recovery needs
 *    a fresh command from a live operator (and latches need a cool reset).
 *  - Heater and roasting drum each have their own output. The heater uses
 *    on/off time-proportioning computed HERE, phase-aligned to millis(). The
 *    D8 drum relay is on/off only: no PWM, so it runs the 37 rpm DC drum
 *    motor at full speed whenever the roast is live. Phase-angle or
 *    random-fire SSRs must NOT be driven this way.
 *  - Every threshold is provisional and REQUIRES_CALIBRATION; treat a serial
 *    monitor session with no mains connected as the only safe first test.
 */

#include <Arduino.h>
#include <string.h>

#include "PINS.h"
#include "CONF.h"
#include "ThermocoupleSensor.h"
#include "ColorSensor.h"
#include "EnoseSensor.h"
#include "AcousticSensor.h"
#include "HeaterSafety.h"
#include "HostLink.h"
#include "HmiLink.h"
#include "RoastControl.h"
#include "ColorSetpoint.h"
#include "Tb6600Nema17.h"

HeaterSafety heaterSafety;
HostLink hostLink;
HmiLink hmiLink;
RoastControl roast;
ThermocoupleSensor thermocouple;
ColorSensor colorSensor;
EnoseSensor enoseSensor;
AcousticSensor acousticSensor;
Tb6600Nema17 dispenserMotor;

uint32_t lastReportMs = 0;
uint32_t calSeq = 0;
bool reportNow = false;
bool sessionWasLive = false;

/* Bean dispenser state. The TB6600/NEMA17 is post-roast only: a live session
   never runs it, and it only turns when the operator starts it while idle or
   after cooling has completed. */
bool dispenserManualOn = false;
bool dispenserAppliedOn = false;

/* ---- helpers ------------------------------------------------------------ */

const char *tripCodeText(HeaterSafety::Trip trip) {
  switch (trip) {
    case HeaterSafety::TRIP_HOST_TIMEOUT:
      return "HOST_TIMEOUT";
    case HeaterSafety::TRIP_HMI_LINK_LOST:
      return "HMI_LINK_LOST";
    case HeaterSafety::TRIP_ESTOP_INPUT:
      return "ESTOP_INPUT";
    case HeaterSafety::TRIP_LOCAL_OVER_TEMP:
      return "LOCAL_OVER_TEMP";
    case HeaterSafety::TRIP_OVER_TEMP:
      return "OVER_TEMPERATURE";
    case HeaterSafety::TRIP_ROR_RUNAWAY:
      return "ROR_RUNAWAY";
    case HeaterSafety::TRIP_PROBE_INVALID:
      return "TC_INVALID_HEATER_OFF";
    default:
      return "UNKNOWN_TRIP";
  }
}

static bool sessionLive() {
  const uint8_t s = roast.roastState();
  return s == ROAST_RUNNING || s == ROAST_HOLD || s == ROAST_COOLING;
}

static void setDispenser(bool on) {
  if (on) {
    if (!dispenserAppliedOn) {
      dispenserMotor.startContinuous(true);
      dispenserAppliedOn = true;
    }
  } else if (dispenserAppliedOn) {
    dispenserMotor.stop();
    dispenserAppliedOn = false;
  }
}

static void abortSessionForTrip(uint32_t now, HeaterSafety::Trip trip) {
  const char *code = tripCodeText(trip);
  char reason[28];
  snprintf(reason, sizeof(reason), "safety:%s", code);
  const char *status =
      (trip == HeaterSafety::TRIP_ESTOP_INPUT) ? "aborted_estop" : "aborted_safety";
  hmiLink.sendEvent(EV_FAULT_TRIP, (uint8_t)trip, 0, 0, roast.sessionMs(now), reason);
  roast.abortToCooling(reason, status);
  dispenserManualOn = false;
}

static void reportFaultEverywhere(const char *code) {
  hostLink.reportFault(code);
  hmiLink.sendEvent(EV_FAULT_TRIP, 0, 0, 0, roast.sessionMs(millis()), code);
}

/* ---- serial service path (bench, no HMI) -------------------------------- */

void dispatchSerial(const Command &cmd) {
  switch (cmd.type) {
    case Command::SET_HEATER:
      if (sessionLive()) {           // the onboard session owns the heater
        hostLink.reportFault("SESSION_ACTIVE");
        break;
      }
      heaterSafety.setHeaterRequest(cmd.heaterOn);
      break;

    case Command::SET_FAN:
      /* Legacy percentage alias for the D8 roasting-drum relay. */
      if (sessionLive()) {
        hostLink.reportFault("SESSION_ACTIVE");
        break;
      }
      heaterSafety.setDrumRelay(cmd.fanPct > 0);
      break;

    case Command::SET_MOTOR_RELAY:
      if (sessionLive()) {
        hostLink.reportFault("SESSION_ACTIVE");
        break;
      }
      if (heaterSafety.latchedFaults() != 0) {
        hostLink.reportFault("SAFETY_LATCHED");
        break;
      }
      heaterSafety.setDrumRelay(cmd.motorRelayOn);
      break;

    case Command::SET_DISPENSER:
      if (sessionLive()) {
        hostLink.reportFault("SESSION_ACTIVE");
        break;
      }
      if (heaterSafety.latchedFaults() != 0) {
        hostLink.reportFault("SAFETY_LATCHED");
        break;
      }
      dispenserManualOn = cmd.dispenserOn;
      break;

    case Command::SET_AUDIO:
      acousticSensor.configure(cmd.audioThreshold > 0, cmd.audioThreshold);
      break;

    case Command::CMD_ESTOP:
      heaterSafety.engageEstop();
      roast.abortToCooling("safety:serial_estop", "aborted_estop");
      dispenserManualOn = false;
      reportFaultEverywhere("ESTOP_ENGAGED");
      break;

    case Command::CMD_RESET:
      if (heaterSafety.resetFaults()) {
        acousticSensor.resetCrackState();
        hostLink.reportFault("RESET_OK");
      } else {
        hostLink.reportFault(heaterSafety.resetRefusal());
      }
      break;

    case Command::CMD_PING:
      hostLink.reportStatus(millis(), heaterSafety.hostLinkAlive(millis()));
      break;

    case Command::POLL:
      reportNow = true;
      break;

    case Command::IGNORED:
      break;  // reserved: accepted so it is not reported as an error

    default:
      hostLink.reportFault("UNKNOWN_COMMAND");
      break;
  }
}

/* ---- HMI command path --------------------------------------------------- */

static uint8_t currentColorStatus() {
  const uint32_t clear = colorSensor.clearHz();
  return (clear < (uint32_t)GEN_COLOR_MIN_HZ ||
          clear > (uint32_t)GEN_COLOR_MAX_HZ)
             ? COLOR_INVALID
             : COLOR_UNCALIBRATED;
}

static bool stageRelevantForProfile(uint8_t profile, uint8_t stage) {
  if (profile >= GEN_PROFILE_COUNT) return false;
  const uint8_t level = GEN_PROFILES[profile].roastLevel;
  switch (stage) {
    case STAGE_CHARGE:
    case STAGE_TURNING_POINT:
    case STAGE_COLOR_CHANGE:
    case STAGE_FIRST_CRACK:
    case STAGE_DONE:
      return true;
    case STAGE_MEDIUM_ROAST:
      return level >= 1;
    case STAGE_SECOND_CRACK:
    case STAGE_DARK_ROAST:
      return level >= 2;
    default:
      return false;
  }
}

uint8_t captureCalibration(uint8_t stage, uint32_t now, const char *&text) {
  if (stage > STAGE_DONE) {
    text = "BAD_STAGE";
    return ACK_ARG;
  }
  const uint8_t rs = roast.roastState();
  const bool live = (rs == ROAST_RUNNING || rs == ROAST_HOLD);
  const bool cooling = (rs == ROAST_COOLING);
  if (!live && !(cooling && stage == STAGE_DONE)) {
    text = "NO_ACTIVE_SESSION";
    return ACK_STATE;
  }
  if (roast.profileIdx() >= GEN_PROFILE_COUNT) {
    text = "SELECT_A_PROFILE_FIRST";
    return ACK_PROFILE;
  }
  if (!stageRelevantForProfile(roast.profileIdx(), stage)) {
    text = "STAGE_NOT_FOR_PROFILE";
    return ACK_ARG;
  }

  const uint8_t quality = roast.tempQuality();
  const float t = roast.filteredTempC();
  const float gas = enoseSensor.gasOhm();
  const float hum = enoseSensor.humidityPct();
  const float pres = enoseSensor.pressureHpa();
  const float enoseT = enoseSensor.sensorTempC();
  if ((quality != TEMP_OK && quality != TEMP_DEGRADED) || isnan(t)) {
    text = "TEMP_INVALID";
    return ACK_GATING;
  }
  if (isnan(gas) || isnan(hum) || isnan(pres) || isnan(enoseT)) {
    text = "BME_INVALID";
    return ACK_GATING;
  }
  if (!colorSensor.valid() || currentColorStatus() == COLOR_INVALID) {
    text = "COLOR_INVALID";
    return ACK_GATING;
  }

  LinkCalCapture cap;
  memset(&cap, 0, sizeof(cap));
  cap.calSeq = ++calSeq;
  cap.sessionMs = roast.sessionMs(now);
  cap.profileIdx = roast.profileIdx();
  cap.stage = stage;
  const float ror = roast.rorCpm();
  const float sp = roast.setpointC();
  cap.tempC10 = (int16_t)(t * 10.0f);
  cap.rorCpm10 = isnan(ror) ? INT16_MIN : (int16_t)(ror * 10.0f);
  cap.setpointC10 = isnan(sp) ? INT16_MIN : (int16_t)(sp * 10.0f);
  cap.dutyPct = (uint8_t)(roast.dutyCmd() + 0.5f);
  cap.drumPct = heaterSafety.drumPercent();
  cap.redHz = colorSensor.redHz();
  cap.greenHz = colorSensor.greenHz();
  cap.blueHz = colorSensor.blueHz();
  cap.clearHz = colorSensor.clearHz();
  const uint32_t sum = cap.redHz + cap.greenHz + cap.blueHz;
  cap.ratio1000 = sum ? (uint16_t)(((uint64_t)cap.redHz * 1000UL) / sum) : 0;
  cap.roastScore = colorSensor.roastScore();
  cap.colorStatus = currentColorStatus();
  cap.gasOhmMilli = (int32_t)(gas * 1000.0f);
  cap.enoseTempC10 = (int16_t)(enoseT * 10.0f);
  cap.humidityPct10 = (int16_t)(hum * 10.0f);
  cap.pressureHpa10 = (uint16_t)(pres * 10.0f);
  cap.enoseFlag = enoseSensor.flag();
  cap.enoseWarmup = enoseSensor.warmupComplete() ? 1 : 0;
  cap.tempQuality = roast.tempQuality();
  cap.sampleCount = (uint8_t)CONF_COLOR_SAMPLE_COUNT;
  cap.validFlags = CAL_VALID_TEMP | CAL_VALID_COLOR | CAL_VALID_BME |
                   (cap.enoseWarmup ? CAL_VALID_WARMUP : 0);
  cap.reserved = 0;

  hmiLink.sendCapture(cap);
  hmiLink.sendEvent(EV_CAL_CAPTURE, stage, cap.profileIdx, cap.ratio1000,
                    cap.sessionMs, "STAGE_CAPTURED");
  text = "CAPTURED";
  return ACK_OK;
}

void dispatchHmi(const HmiLink::Command &hc, uint32_t now) {
  const LinkCmd &cmd = hc.cmd;
  const char *text = "OK";
  uint8_t result = ACK_OK;
  bool ackAfterSend = true;  // OP_PAIR reconfigures the link: ack first

  switch (cmd.opcode) {
    case OP_START: {
      const uint16_t latched = heaterSafety.latchedFaults();
      if (latched != 0) {
        result = ACK_GATING;
        text = "SAFETY_LATCHED";
      } else {
        result = roast.start(cmd.a, cmd.b, text);
        if (result == ACK_OK) dispenserManualOn = false;
      }
      break;
    }
    case OP_HOLD:
      result = roast.hold(text);
      break;
    case OP_RESUME:
      result = roast.resume(text);
      break;
    case OP_COOL:
      result = roast.cool(text, "stopped");
      break;

    case OP_ESTOP:
      heaterSafety.engageEstop();
      roast.abortToCooling("safety:operator_estop", "aborted_estop");
      dispenserManualOn = false;
      hmiLink.sendEvent(EV_FAULT_TRIP, F_ESTOP, 0, 0, roast.sessionMs(now),
                        "OPERATOR_ESTOP");
      text = "OK";
      break;

    case OP_RESET:
      if (heaterSafety.resetFaults()) {
        acousticSensor.resetCrackState();
        text = "OK";
      } else {
        text = heaterSafety.resetRefusal();
        result = (strcmp(text, "ESTOP_STILL_ACTIVE") == 0) ? ACK_STATE : ACK_GATING;
      }
      break;

    case OP_SET_DUTY:
      result = roast.setDuty(cmd.a, text);
      break;
    case OP_SET_MODE:
      result = roast.setMode(cmd.a, text);
      break;
    case OP_SELECT_PROFILE:
      result = roast.selectProfile(cmd.a, text);
      break;
    case OP_SET_SETPOINT:
      result = roast.setSetpoint(cmd.b, text);
      break;
    case OP_CONFIRM_STAGE:
      result = roast.confirmStage(cmd.a, text);
      break;
    case OP_CONFIRM_ENDPOINT:
      result = roast.confirmEndpoint(text);
      break;

    case OP_SET_FAN:
      /* Legacy percentage alias: the D8 drum relay is on/off only. */
      if (sessionLive()) {
        result = ACK_STATE;
        text = "SESSION_ACTIVE";
      } else {
        heaterSafety.setDrumRelay(cmd.a != 0);
        text = (cmd.a != 0) ? "DRUM_ON" : "DRUM_OFF";
      }
      break;

    case OP_SET_HEATER_RELAY:
      if (cmd.a > 1) {
        result = ACK_ARG;
        text = "BAD_RELAY_STATE";
        break;
      }
      if (sessionLive()) {
        result = ACK_STATE;
        text = "SESSION_ACTIVE";
        break;
      }
      if (heaterSafety.latchedFaults() != 0) {
        result = ACK_GATING;
        text = "SAFETY_LATCHED";
        break;
      }
      if (cmd.a != 0 && !heaterSafety.probeValid()) {
        result = ACK_GATING;
        text = "TEMP_INVALID";
        break;
      }
      heaterSafety.setHeaterRequest(cmd.a != 0);
      text = (cmd.a != 0) ? "HEATER_ON" : "HEATER_OFF";
      break;

    case OP_SET_DRUM_RELAY:
      /* Idle-only manual test of the active-low D8 roasting-drum relay. */
      if (cmd.a > 1) {
        result = ACK_ARG;
        text = "BAD_RELAY_STATE";
        break;
      }
      if (sessionLive()) {
        result = ACK_STATE;
        text = "SESSION_ACTIVE";
        break;
      }
      if (heaterSafety.latchedFaults() != 0) {
        result = ACK_GATING;
        text = "SAFETY_LATCHED";
        break;
      }
      heaterSafety.setDrumRelay(cmd.a != 0);
      hmiLink.sendEvent(EV_DRUM_RELAY, cmd.a, 0, 0, roast.sessionMs(now),
                        (cmd.a != 0) ? "DRUM_RELAY_ON" : "DRUM_RELAY_OFF");
      text = (cmd.a != 0) ? "DRUM_ON" : "DRUM_OFF";
      break;

    case OP_SET_DISPENSER: {
      /* TB6600/NEMA17 bean dispenser: post-roast/idle only, never live. */
      if (sessionLive()) {
        result = ACK_STATE;
        text = "SESSION_ACTIVE";
        break;
      }
      if (cmd.a > MOTOR_CMD_FORWARD) {
        result = ACK_ARG;
        text = "BAD_DISPENSER_CMD";
        break;
      }
      if (heaterSafety.latchedFaults() != 0) {
        result = ACK_GATING;
        text = "SAFETY_LATCHED";
        break;
      }
      if (cmd.b > 0) {
        /* Optional speed override, clamped to a sane dispensing range. */
        int16_t sps = cmd.b;
        if (sps < 100) sps = 100;
        if (sps > 3000) sps = 3000;
        dispenserMotor.setMaxSpeed((float)sps);
      }
      if (cmd.a == MOTOR_CMD_STOP) {
        dispenserManualOn = false;
        text = "DISPENSER_OFF";
      } else {
        dispenserManualOn = true;
        text = "DISPENSER_ON";
      }
      hmiLink.sendEvent(EV_DISPENSER, cmd.a, 0, 0, roast.sessionMs(now), text);
      break;
    }

    case OP_CAL_COLOR_DARK:
      if (sessionLive()) {
        result = ACK_STATE;
        text = "SESSION_ACTIVE";
        break;
      }
      colorSensor.calibrateDark();
      colorSensor.update();
      text = "COLOR_DARK_OK";
      break;

    case OP_CAL_COLOR_WHITE:
      if (sessionLive()) {
        result = ACK_STATE;
        text = "SESSION_ACTIVE";
        break;
      }
      colorSensor.calibrateReference();
      colorSensor.update();
      text = "COLOR_REF_OK";
      break;

    case OP_CAL_BME_CHECK: {
      const bool ok = !isnan(enoseSensor.gasOhm()) &&
                      !isnan(enoseSensor.sensorTempC()) &&
                      !isnan(enoseSensor.humidityPct()) &&
                      !isnan(enoseSensor.pressureHpa());
      if (!ok) {
        result = ACK_GATING;
        text = "BME_INVALID";
      } else {
        text = enoseSensor.warmupComplete() ? "BME_OK" : "BME_WARMING";
      }
      break;
    }

    case OP_CAL_CAPTURE:
      result = captureCalibration(cmd.a, now, text);
      break;

    case OP_PAIR:
      if (cmd.a == HMI_PAIR_MAGIC) {
        hmiLink.sendAck(hc.seq, ACK_OK, cmd.opcode,
                        heaterSafety.activeFaults(now) | roast.extraFaults(),
                        "LINK_RESTARTED");
        hmiLink.openPairing(now);
        ackAfterSend = false;
      } else {
        result = ACK_ARG;
        text = "BAD_PAIR_MAGIC";
      }
      break;

    default:
      result = ACK_ARG;
      text = "UNKNOWN_OPCODE";
      break;
  }

  if (ackAfterSend) {
    hmiLink.sendAck(hc.seq, result, cmd.opcode,
                    heaterSafety.activeFaults(now) | roast.extraFaults(), text);
  }
}

/* ---- telemetry ---------------------------------------------------------- */

void reportTelemetry(uint32_t now) {
  /* The BME688 reading blocks for roughly 200 ms: it belongs here, once per
     report, and never in the interlock path. */
  enoseSensor.update(now);

  SensorFrame frame;
  frame.temperatureC = thermocouple.temperatureC();
  frame.temperatureFlag = thermocouple.flag();
  frame.redHz = colorSensor.redHz();
  frame.greenHz = colorSensor.greenHz();
  frame.blueHz = colorSensor.blueHz();
  frame.clearHz = colorSensor.clearHz();
  frame.gasOhm = enoseSensor.gasOhm();
  frame.sensorTempC = enoseSensor.sensorTempC();
  frame.humidityPct = enoseSensor.humidityPct();
  frame.pressureHpa = enoseSensor.pressureHpa();
  frame.enoseFlag = enoseSensor.flag();
  frame.enoseWarmup = enoseSensor.warmupComplete();

  hostLink.reportSensors(frame, now, heaterSafety.hostLinkAlive(now));
}

void buildState(LinkState &st, uint32_t now) {
  memset(&st, 0, sizeof(st));
  st.uptimeMs = now;
  st.sessionMs = roast.sessionMs(now);

  const float t = roast.filteredTempC();
  const float ror = roast.rorCpm();
  const float sp = roast.setpointC();
  st.tempC10 = isnan(t) ? INT16_MIN : (int16_t)(t * 10.0f);
  st.rorCpm10 = isnan(ror) ? INT16_MIN : (int16_t)(ror * 10.0f);
  st.setpointC10 = isnan(sp) ? INT16_MIN : (int16_t)(sp * 10.0f);
  st.tempQuality = roast.tempQuality();
  st.roastState = roast.roastState();
  st.mode = roast.mode();
  st.stage = roast.stage();
  st.stageMethod = roast.stageMethod();
  st.stageConfirmed = roast.stageConfirmed() ? 1 : 0;
  st.dutyCmd = (uint8_t)(roast.dutyCmd() + 0.5f);
  st.dutyApp = (uint8_t)(roast.dutyApplied() + 0.5f);
  st.drumPct = heaterSafety.drumPercent();
  st.relayOn = heaterSafety.heaterOutput() ? 1 : 0;
  st.profileIdx = roast.profileIdx();
  st.endpointPending = roast.endpointPending() ? 1 : 0;

  uint16_t active = heaterSafety.activeFaults(now) | roast.extraFaults();
  const float sensorT = enoseSensor.sensorTempC();
  if (!isnan(sensorT) && sensorT > GEN_ENOSE_MAX_C) active |= F_ENOSE_HOT;
  st.faultsActive = active;
  st.faultsLatched = heaterSafety.latchedFaults();

  st.clearHz = colorSensor.clearHz();
  st.redHz = colorSensor.redHz();
  st.greenHz = colorSensor.greenHz();
  st.blueHz = colorSensor.blueHz();
  st.roastScore = colorSensor.valid() ? colorSensor.roastScore()
                                     : LINK_ROAST_SCORE_NA;

  const float gas = enoseSensor.gasOhm();
  st.gasOhmMilli = isnan(gas) ? INT32_MIN : (int32_t)(gas * 1000.0f);

  const float hum = enoseSensor.humidityPct();
  st.humidityPct10 = isnan(hum) ? INT16_MIN : (int16_t)(hum * 10.0f);
  const float pres = enoseSensor.pressureHpa();
  st.pressureHpa10 = isnan(pres) ? 0 : (uint16_t)(pres * 10.0f);
  st.enoseTempC10 = isnan(sensorT) ? INT16_MIN : (int16_t)(sensorT * 10.0f);

  st.dispenserOn = dispenserAppliedOn ? 1 : 0;
  st.dispenserDir = 1;  // single-direction dispenser (no reverse)
  st.dispenserSpeedSps = (int16_t)dispenserMotor.commandedSpeed();

  const uint32_t clear = colorSensor.clearHz();
  st.colorStatus = (clear < (uint32_t)GEN_COLOR_MIN_HZ ||
                    clear > (uint32_t)GEN_COLOR_MAX_HZ)
                       ? COLOR_INVALID
                       : COLOR_UNCALIBRATED;  // no CIELAB on the MCU (docs/13)
}

/* ---- sketch ------------------------------------------------------------- */

void setup() {
  Serial.begin(SERIAL_BAUD);      // USB service/bench port
  /* Serial1 (18/19) is the HMI cable; HmiLink::begin() starts it. */

  hostLink.begin(Serial, heaterSafety);
  heaterSafety.begin();
  roast.begin();

  colorSensor.begin();
  acousticSensor.begin();
  thermocouple.begin();
  enoseSensor.begin();
  dispenserMotor.begin();

  if (!hmiLink.begin()) {
    hostLink.reportFault("HMI_UART_INIT_FAILED");
  }

  hostLink.emitBanner();

  if (const char *code = thermocouple.takeFault()) {
    hostLink.reportFault(code);
  }
  if (const char *code = enoseSensor.takeFault()) {
    hostLink.reportFault(code);
  }
}

void loop() {
  uint32_t now = millis();

  /* 0. STEP pulses: run() must be called continuously while moving. */
  dispenserMotor.run();

  /* 1. Serial service commands. A recognized command refreshes the serial
        watchdog; anything else leaves it running so noise cannot keep a dead
        host alive. */
  Command cmd;
  while (hostLink.readCommand(cmd)) {
    dispatchSerial(cmd);
  }

  /* 2. HMI link: proof of life first, then queued commands. */
  if (hmiLink.linkOk(now)) {
    heaterSafety.onHmiFrame(now);
  }
  HmiLink::Command hc;
  while (hmiLink.takeCommand(hc)) {
    dispatchHmi(hc, now);
  }

  /* 3. Probe first, then every interlock in one place. This is what removes
        heater power on a fault, on every single pass of the loop. A reading
        the roast controller judges stale is fed as NAN so the probe interlock
        covers staleness too. */
  thermocouple.update(now);
  const bool stale = (roast.tempQuality() == TEMP_STALE);
  heaterSafety.setProbeReading(stale ? NAN : thermocouple.temperatureC());
  heaterSafety.service(now);

  /* 4. One-shot fault codes: once per outage or command, never a flood. */
  HeaterSafety::Trip trip = heaterSafety.takeTrip();
  if (trip != HeaterSafety::TRIP_NONE) {
    const char *code = tripCodeText(trip);
    hostLink.reportFault(code);
    abortSessionForTrip(now, trip);
  }
  if (const char *code = thermocouple.takeFault()) {
    reportFaultEverywhere(code);
  }
  if (const char *code = enoseSensor.takeFault()) {
    reportFaultEverywhere(code);
  }

  /* 5. Acoustic events: serial debug frame first (host parser contract),
        then the onboard stage detector. */
  colorSensor.service(now);
  acousticSensor.service(now);

  CrackEvent crack;
  if (acousticSensor.takeEvent(crack)) {
    hostLink.emitCrack(crack.kind, crack.confidence, now);
    roast.notifyAcoustic(crack.kind, crack.confidence);
  }

  /* 6. The onboard session: temperature processing, stages, endpoint, control
        tick, cooling. Runs every pass; internal ticks are period-gated. */
  RoastControl::Sample sample;
  sample.nowMs = now;
  sample.tempC = thermocouple.temperatureC();
  sample.tempFlag = thermocouple.flag();
  sample.gasOhm = enoseSensor.gasOhm();
  sample.colorRatio = ColorSetpoint::browningRatio(
      colorSensor.redHz(), colorSensor.greenHz(), colorSensor.blueHz());
  const float enoseTemp = enoseSensor.sensorTempC();
  sample.enoseHot = !isnan(enoseTemp) && enoseTemp > GEN_ENOSE_MAX_C;
  roast.service(sample);

  if (roast.consumeRunaway()) {
    heaterSafety.latchRunaway();
    abortSessionForTrip(now, HeaterSafety::TRIP_ROR_RUNAWAY);
  }

  /* 7. Outputs. While a session is live the onboard controller is the single
        writer of heater duty and roasting-drum relay; the serial/HMI paths may
        only toggle the drum relay manually while no session is running
        (dispatch enforces that). */
  const uint8_t rs = roast.roastState();
  const bool live = sessionLive();
  if (live) {
    heaterSafety.setDutyRequest(rs == ROAST_RUNNING ? roast.dutyApplied() : 0.0f);
    /* D8 active-low relay runs the 37 rpm DC roasting drum so beans are mixed
       through RUNNING, HOLD and COOLING. Drop it if any safety latch or
       E-stop engages while the live state is cooling down. */
    const bool drumSafe = !heaterSafety.estopLatched() &&
                          heaterSafety.latchedFaults() == 0;
    heaterSafety.setDrumRelay(drumSafe && GEN_ROAST_DRUM_ON != 0);
  } else if (sessionWasLive) {
    /* Transitioned out of a live session this pass: explicitly drop both the
       heater SSR duty and the drum relay so the machine is fully off. The
       heater duty was being written every loop while live, so it must be
       zeroed on the way out; the drum relay was written on every live pass
       too. */
    heaterSafety.setDutyRequest(0.0f);
    heaterSafety.setDrumRelay(false);
  } else if (heaterSafety.latchedFaults() != 0 ||
             !heaterSafety.linkAlive(now)) {
    /* Idle and quiet: the idle-only manual drum test drops on a latch or
       when both links go quiet. This does NOT touch the idle manual heater
       test (OP_SET_HEATER_RELAY) so it can still be used for commissioning. */
    heaterSafety.setDrumRelay(false);
  }
  sessionWasLive = live;

  /* 7b. Bean dispenser (TB6600/NEMA17) is post-roast only: a live roast never
        runs it and clears any manual run so it cannot restart after cooling.
        The operator starts it once idle/done; any latch, E-stop or quiet link
        stops and clears it. */
  if (live) dispenserManualOn = false;
  const bool dispenserForbidden =
      live || heaterSafety.estopLatched() ||
      heaterSafety.latchedFaults() != 0 || !heaterSafety.linkAlive(now);
  if (dispenserForbidden) dispenserManualOn = false;
  const bool dispenserWanted = !dispenserForbidden && dispenserManualOn;
  setDispenser(dispenserWanted);
  dispenserMotor.run();

  /* 8. Session events (stage, faults, cooling, heater commands) -> HMI log. */
  RoastControl::Event ev;
  while (roast.takeEvent(ev)) {
    hmiLink.sendEvent(ev.type, ev.a, ev.b, ev.value, roast.sessionMs(now), ev.text);
  }

  /* 9. Telemetry at the report cadence (or immediately after CMD,POLL). */
  if (reportNow || (now - lastReportMs) >= REPORT_PERIOD_MS) {
    lastReportMs = now;
    reportNow = false;
    reportTelemetry(now);
    digitalWrite(PIN_STATUS_LED,
                 heaterSafety.estopLatched() ? HIGH : !digitalRead(PIN_STATUS_LED));
  }

  /* 10. HMI state frames (service() rate-limits to LINK_STATE_PERIOD_MS). */
  LinkState st;
  buildState(st, now);
  hmiLink.service(now, st);
}
