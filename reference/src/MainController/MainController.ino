/*
 * MainController.ino — Colaromatic combined sensor monitor
 * ---------------------------------------------------------------------------
 * Merges the three sample sketches into one firmware and prints every sensor
 * value to the Serial Monitor once per second:
 *
 *   sample/tcs3200_color_sensor        -> Tcs3200Sensor.h / .cpp
 *   sample/bme688_temp_pres_hum_gas    -> Bme688Sensor.h / .cpp
 *   sample/max6675_temp_sensor         -> Max6675Sensor.h / .cpp
 *
 * Actuator outputs (ActuatorOutput.h / .cpp):
 *   - SSR1  on PIN_SSR1  (D6), active HIGH
 *   - SSR2  on PIN_SSR2  (D7), active HIGH
 *   - Relay on PIN_RELAY (D8), active LOW
 *   All start OFF. Control them from the Serial Monitor, one per line:
 *     SSR1:ON   SSR1:OFF   SSR2:ON   SSR2:OFF   RELAY:ON   RELAY:OFF
 *
 * Stepper (Tb6600Nema17.h / .cpp):
 *   - TB6600 driver + NEMA17 on STEP/DIR/ENA, non-blocking motion.
 *   Jog it with MOTOR:<steps> or run MOTOR:TEST (send HELP for the list).
 *
 * Pin assignments : PINS.h
 * All settings    : CONF.h  (baud rate, report interval, oversampling,
 *                             calibration, roast thresholds, ...)
 *
 * Required libraries (Arduino IDE -> Tools -> Manage Libraries):
 *   - "Adafruit BME680 Library"  (also install "Adafruit Unified Sensor")
 *   - "MAX6675 library" by Ryan McLaughlin
 *   - "AccelStepper" by Mike McCauley
 *
 * Target board: Arduino Mega 2560
 */

#include <Arduino.h>

#include "PINS.h"
#include "CONF.h"

#include "Bme688Sensor.h"
#include "Max6675Sensor.h"
#include "Tcs3200Sensor.h"
#include "ActuatorOutput.h"
#include "Tb6600Nema17.h"

// ---------------------------------------------------------------------------
// Module instances
// ---------------------------------------------------------------------------
Bme688Sensor  bme;
Max6675Sensor thermocouple;
Tcs3200Sensor color;

// SSR1/SSR2 energise on HIGH, the relay board energises on LOW (see CONF.h).
ActuatorOutput ssr1(PIN_SSR1, CONF_SSR1_ACTIVE_HIGH != 0,
                    CONF_SSR1_BOOT_ON != 0);
ActuatorOutput ssr2(PIN_SSR2, CONF_SSR2_ACTIVE_HIGH != 0,
                    CONF_SSR2_BOOT_ON != 0);
ActuatorOutput relay(PIN_RELAY, CONF_RELAY_ACTIVE_HIGH != 0,
                     CONF_RELAY_BOOT_ON != 0);

Tb6600Nema17 motor;

// ---------------------------------------------------------------------------
// Runtime state
// ---------------------------------------------------------------------------
static unsigned long s_lastReportMs = 0;
static uint32_t      s_reportCount  = 0;
static bool          s_bmePresent   = false;

// MOTOR:TEST runs a slow 1-revolution back-and-forth until stopped.
static bool   s_motorTest    = false;
static int8_t s_motorTestDir = 1;

// ---------------------------------------------------------------------------
// Output helpers
// ---------------------------------------------------------------------------
static void printState(const __FlashStringHelper* name, bool ok,
                       const __FlashStringHelper* failNote = nullptr) {
  Serial.print(name);
  Serial.print(F(" .... "));
  if (ok) {
    Serial.println(F("OK"));
  } else if (failNote != nullptr) {
    Serial.print(F("FAIL ("));
    Serial.print(failNote);
    Serial.println(F(")"));
  } else {
    Serial.println(F("FAIL"));
  }
}

static void printLine(const __FlashStringHelper* label, float value,
                      const __FlashStringHelper* unit, uint8_t decimals = 2) {
  Serial.print(F("   "));
  Serial.print(label);
  Serial.print(F(": "));
  Serial.print(value, decimals);
  Serial.print(' ');
  Serial.println(unit);
}

static void printOutput(const __FlashStringHelper* name,
                        const ActuatorOutput& out) {
  Serial.print(F("   "));
  Serial.print(name);
  Serial.print(F(" (D"));
  Serial.print(out.pin());
  Serial.print(F(", active "));
  Serial.print(out.isActiveHigh() ? F("HIGH") : F("LOW"));
  Serial.print(F(") : "));
  Serial.println(out.isOn() ? F("ON") : F("OFF"));
}

static void printMotorStatus() {
  const float rev = motor.currentPosition() / motor.stepsPerRevolution();

  Serial.print(F("   Position : "));
  Serial.print(motor.currentPosition());
  Serial.print(F(" steps ("));
  Serial.print(rev, 2);
  Serial.println(F(" rev)"));

  Serial.print(F("   Target   : "));
  Serial.print(motor.targetPosition());
  Serial.println(F(" steps"));

  Serial.print(F("   Speed    : "));
  Serial.print(motor.speed(), 1);
  Serial.println(F(" steps/s"));

  Serial.print(F("   Driver   : "));
  Serial.println(motor.isEnabled() ? F("ENABLED") : F("DISABLED"));
}

#if CONF_COLOR_CALIBRATE_ON_BOOT
static void countdown(uint8_t seconds) {
  for (int8_t i = (int8_t)seconds; i > 0; i--) {
    Serial.print(i);
    Serial.print(' ');
    delay(1000);
  }
  Serial.println();
}

static void runColorCalibration() {
  Serial.println();
  Serial.println(F("--- TCS3200 guided calibration -------------------------"));
  Serial.println(F("Hold a matte BLACK surface ~1.5 cm from the sensor."));
  countdown(CONF_COLOR_CAL_HOLD_S);
  color.calibrateDark();
  Serial.println(F("Dark reference stored."));

  Serial.println(F("Now hold the BRIGHT reference (white card / raw bean)."));
  countdown(CONF_COLOR_CAL_HOLD_S);
  color.calibrateReference();
  Serial.println(F("Bright reference stored."));

  Serial.print(F("Calibration -> dark R/G/B = "));
  Serial.print(color.darkReference()[0]);
  Serial.print('/');
  Serial.print(color.darkReference()[1]);
  Serial.print('/');
  Serial.print(color.darkReference()[2]);
  Serial.print(F(" Hz, bright R/G/B = "));
  Serial.print(color.brightReference()[0]);
  Serial.print('/');
  Serial.print(color.brightReference()[1]);
  Serial.print('/');
  Serial.println(color.brightReference()[2]);
  Serial.println(F("--------------------------------------------------------"));
}
#endif

// ---------------------------------------------------------------------------
// Serial commands (CONF_SERIAL_COMMANDS)
//   SSR1:ON / SSR1:OFF / SSR2:ON / SSR2:OFF / RELAY:ON / RELAY:OFF
//   MOTOR:<steps> / MOTOR:ABS:<steps> / MOTOR:STOP / MOTOR:ZERO
//   MOTOR:ENABLE / MOTOR:DISABLE / MOTOR:STATUS / HELP
// ---------------------------------------------------------------------------
#if CONF_SERIAL_COMMANDS
static void printHelp() {
  Serial.println(F("Commands (one per line):"));
  Serial.println(F("  SSR1:ON    SSR1:OFF"));
  Serial.println(F("  SSR2:ON    SSR2:OFF"));
  Serial.println(F("  RELAY:ON   RELAY:OFF"));
  Serial.println(F("  MOTOR:<steps>      relative move, e.g. MOTOR:3200"));
  Serial.println(F("  MOTOR:ABS:<steps>  absolute position"));
  Serial.println(F("  MOTOR:STOP         MOTOR:ZERO"));
  Serial.println(F("  MOTOR:ENABLE       MOTOR:DISABLE"));
  Serial.println(F("  MOTOR:TEST         slow 1-rev back and forth"));
  Serial.println(F("  MOTOR:SPEED:<sps>  max speed, e.g. MOTOR:SPEED:500"));
  Serial.println(F("  MOTOR:STATUS       HELP"));
}

static bool parseOnOff(const String& text, bool& on) {
  if (text.equalsIgnoreCase("ON") || text == "1") {
    on = true;
    return true;
  }
  if (text.equalsIgnoreCase("OFF") || text == "0") {
    on = false;
    return true;
  }
  return false;
}

static void applyOutputText(const __FlashStringHelper* name,
                            ActuatorOutput& out, const String& value) {
  bool on = false;
  if (!parseOnOff(value, on)) {
    Serial.print(name);
    Serial.println(F(": use ON or OFF"));
    return;
  }

  out.set(on);
  Serial.print(name);
  Serial.print(':');
  Serial.println(out.isOn() ? F("ON") : F("OFF"));
}

static bool parseLong(const String& text, long& value) {
  if (text.length() == 0) {
    return false;
  }
  char* end = nullptr;
  const long parsed = strtol(text.c_str(), &end, 10);
  if (end == text.c_str() || *end != '\0') {
    return false;
  }
  value = parsed;
  return true;
}

static bool parseFloat(const String& text, float& value) {
  if (text.length() == 0) {
    return false;
  }
  char* end = nullptr;
  const double parsed = strtod(text.c_str(), &end);  // avr-libc has no strtof
  if (end == text.c_str() || *end != '\0') {
    return false;
  }
  value = (float)parsed;
  return true;
}

static void printMoveAck(long targetSteps) {
  Serial.print(F("MOTOR: target "));
  Serial.print(targetSteps);
  Serial.print(F(" steps ("));
  Serial.print(targetSteps / motor.stepsPerRevolution(), 2);
  Serial.println(F(" rev)"));
}

static void handleMotorCommand(const String& arg1, const String& arg2) {
  String cmd = arg1;
  cmd.toUpperCase();

  if (cmd.length() == 0 || cmd == "STATUS") {
    Serial.println(F("MOTOR (TB6600 + NEMA17)"));
    printMotorStatus();
    return;
  }

  if (cmd == "STOP") {
    s_motorTest = false;
    motor.stop();
    Serial.println(F("MOTOR: decelerating to stop."));
    return;
  }

  if (cmd == "ENABLE") {
    motor.enable();
    Serial.println(motor.isEnabled() ? F("MOTOR: ENABLED")
                                     : F("MOTOR: ENA not configured."));
    return;
  }

  if (cmd == "DISABLE") {
    s_motorTest = false;
    motor.disable();
    Serial.println(motor.isEnabled()
                       ? F("MOTOR: ENA not configured, stays enabled.")
                       : F("MOTOR: stopping, then DISABLED."));
    return;
  }

  if (cmd == "ZERO") {
    s_motorTest = false;
    motor.setCurrentPosition(0);
    Serial.println(F("MOTOR: position reset to 0."));
    return;
  }

  if (cmd == "TEST") {
    s_motorTest = !s_motorTest;
    if (s_motorTest) {
      s_motorTestDir = 1;
      motor.moveRelative(CONF_TB6600_TEST_STEPS);
      Serial.println(F("MOTOR: TEST on (slow 1-rev back and forth)."));
    } else {
      motor.stop();
      Serial.println(F("MOTOR: TEST off."));
    }
    return;
  }

  if (cmd == "SPEED") {
    float stepsPerSecond = 0.0f;
    if (!parseFloat(arg2, stepsPerSecond) || stepsPerSecond <= 0.0f) {
      Serial.println(F("Use: MOTOR:SPEED:<steps per second>"));
      return;
    }
    motor.setMaxSpeed(stepsPerSecond);
    Serial.print(F("MOTOR: max speed "));
    Serial.print(stepsPerSecond, 0);
    Serial.println(F(" steps/s"));
    return;
  }

  long steps = 0;

  if (cmd == "ABS") {
    if (!parseLong(arg2, steps)) {
      Serial.println(F("Use: MOTOR:ABS:<steps>"));
      return;
    }
    s_motorTest = false;
    motor.moveTo(steps);
    printMoveAck(motor.targetPosition());
    return;
  }

  if (!parseLong(arg1, steps)) {
    Serial.println(F("Use: MOTOR:<steps> | MOTOR:ABS:<steps> | MOTOR:STOP | "
                     "MOTOR:ZERO | MOTOR:STATUS"));
    return;
  }

  s_motorTest = false;
  motor.moveRelative(steps);
  printMoveAck(motor.targetPosition());
}

static void handleCommand(String line) {
  line.trim();
  if (line.length() == 0) {
    return;
  }

  const int firstSep = line.indexOf(':');
  String name = (firstSep < 0) ? line : line.substring(0, firstSep);
  name.trim();
  name.toUpperCase();

  String arg1;
  String arg2;
  if (firstSep >= 0) {
    const String rest = line.substring(firstSep + 1);
    const int secondSep = rest.indexOf(':');
    if (secondSep < 0) {
      arg1 = rest;
    } else {
      arg1 = rest.substring(0, secondSep);
      arg2 = rest.substring(secondSep + 1);
    }
    arg1.trim();
    arg2.trim();
  }

  if (name == "SSR1") {
    applyOutputText(F("SSR1"), ssr1, arg1);
  } else if (name == "SSR2") {
    applyOutputText(F("SSR2"), ssr2, arg1);
  } else if (name == "RELAY") {
    applyOutputText(F("RELAY"), relay, arg1);
  } else if (name == "MOTOR") {
    handleMotorCommand(arg1, arg2);
  } else if (name == "HELP" || name == "?") {
    printHelp();
  } else {
    Serial.print(F("Unknown command: "));
    Serial.println(line);
    printHelp();
  }
}

static void pollSerialCommands() {
  if (Serial.available() <= 0) {
    return;
  }

  const String line = Serial.readStringUntil('\n');
  handleCommand(line);
}
#endif  // CONF_SERIAL_COMMANDS

// ---------------------------------------------------------------------------
// Report
// ---------------------------------------------------------------------------
static void printReport(unsigned long now) {
  const bool bmeOk   = bme.update();
  const bool tcOk    = thermocouple.update();
  const bool colorOk = color.update();

  Serial.println();
  Serial.println(F("----------------------------------------------------------"));
  Serial.print(F("[REPORT "));
  Serial.print(++s_reportCount);
  Serial.print(F("]  uptime "));
  Serial.print(now / 1000.0f, 1);
  Serial.println(F(" s"));

  // --- BME688 -------------------------------------------------------------
  printState(F("BME688 "), bmeOk,
             s_bmePresent ? nullptr : F("not detected at boot"));
  if (bmeOk) {
    const Bme688Reading& r = bme.reading();
    printLine(F("Temp     "), r.temperatureC, F("C"));
    printLine(F("Pressure "), r.pressureHpa, F("hPa"));
    printLine(F("Humidity "), r.humidityPct, F("%"));
    printLine(F("Gas      "), r.gasResistanceKOhm, F("kOhm"));
    printLine(F("Altitude "), r.altitudeM, F("m"), 1);
  }

  // --- MAX6675 ------------------------------------------------------------
  printState(F("MAX6675"), tcOk);
  if (tcOk) {
    printLine(F("Temp     "), thermocouple.reading().celsius, F("C"));
  } else {
    Serial.println(F("   Temp     : open thermocouple / no reply"));
  }
  Serial.print(F("   Errors   : "));
  Serial.println(thermocouple.errorCount());

  // --- TCS3200 ------------------------------------------------------------
  printState(F("TCS3200"), colorOk);
  if (colorOk) {
    const Tcs3200Reading& c = color.reading();

    Serial.print(F("   Raw      : R="));
    Serial.print(c.rawR);
    Serial.print(F(" Hz  G="));
    Serial.print(c.rawG);
    Serial.print(F(" Hz  B="));
    Serial.print(c.rawB);
    Serial.println(F(" Hz"));

    Serial.print(F("   RGB      : ("));
    Serial.print(c.r);
    Serial.print(F(", "));
    Serial.print(c.g);
    Serial.print(F(", "));
    Serial.print(c.b);
    Serial.println(')');

    Serial.print(F("   Roast    : "));
    Serial.print(c.roastScore);
    Serial.print(F("/100 - "));
    Serial.println(c.stage);
  } else {
    Serial.println(F("   No pulses on OUT - check 5 V, wiring and LED."));
  }

  // --- Outputs ------------------------------------------------------------
  Serial.println(F("OUTPUTS"));
  printOutput(F("SSR1 "), ssr1);
  printOutput(F("SSR2 "), ssr2);
  printOutput(F("Relay"), relay);

  // --- Motor --------------------------------------------------------------
  Serial.println(F("MOTOR (TB6600 + NEMA17)"));
  printMotorStatus();

  Serial.println(F("----------------------------------------------------------"));
}

// ---------------------------------------------------------------------------
// Arduino entry points
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(CONF_SERIAL_BAUD);
  Serial.setTimeout(CONF_CMD_TIMEOUT_MS);
  delay(200);

  Serial.println();
  Serial.println(F("=========================================================="));
  Serial.println(F("  COLAROMATIC - MainController"));
  Serial.println(F("  BME688 + MAX6675 + TCS3200 combined sensor monitor"));
  Serial.println(F("=========================================================="));

  s_bmePresent = bme.begin();
  printState(F("BME688 "), s_bmePresent,
             s_bmePresent ? nullptr : F("check wiring / address"));

  thermocouple.begin();
  printState(F("MAX6675"), thermocouple.update());

  color.begin();
#if CONF_COLOR_CALIBRATE_ON_BOOT
  runColorCalibration();
#endif
  printState(F("TCS3200"), color.update());

  ssr1.begin();
  ssr2.begin();
  relay.begin();

  motor.begin();

  Serial.println();
  printOutput(F("SSR1 "), ssr1);
  printOutput(F("SSR2 "), ssr2);
  printOutput(F("Relay"), relay);
  Serial.println(F("MOTOR (TB6600 + NEMA17)"));
  printMotorStatus();
  Serial.print(F("   Config   : "));
  Serial.print(motor.stepsPerRevolution(), 0);
  Serial.print(F(" steps/rev, ENA "));
#if CONF_TB6600_USE_ENABLE
  Serial.println(F("driven by the controller."));
#else
  Serial.println(F("not driven (leave ENA+ unconnected)."));
#endif
#if CONF_SERIAL_COMMANDS
  Serial.println(F("Send SSR1:ON, SSR2:ON, RELAY:ON, ... (HELP for the list)."));
  Serial.println(F("Motor check: send MOTOR:TEST."));
#endif

  Serial.println();
  Serial.print(F("Reporting every "));
  Serial.print(CONF_REPORT_INTERVAL_MS);
  Serial.println(F(" ms. Waiting for the first report..."));
  Serial.println();

  s_lastReportMs = millis();
}

void loop() {
  const unsigned long now = millis();

#if CONF_SERIAL_COMMANDS
  pollSerialCommands();
#endif

  // STEP pulses: run() must be called continuously while moving.
  motor.run();

  // MOTOR:TEST keeps a slow 1-revolution back-and-forth going.
  if (s_motorTest && !motor.isMoving()) {
    motor.moveRelative((long)s_motorTestDir * CONF_TB6600_TEST_STEPS);
    s_motorTestDir = (s_motorTestDir > 0) ? -1 : 1;
  }

  if (now - s_lastReportMs >= CONF_REPORT_INTERVAL_MS) {
    s_lastReportMs += CONF_REPORT_INTERVAL_MS;

    // Guard against a long stall (e.g. sensor timeout) queuing up reports.
    if (now - s_lastReportMs >= CONF_REPORT_INTERVAL_MS) {
      s_lastReportMs = now;
    }

    printReport(now);
  }

  // Only sleep while the motor is idle, otherwise the step rate is capped.
  if (!motor.isMoving()) {
    delay(CONF_LOOP_DELAY_MS);
  }
}
