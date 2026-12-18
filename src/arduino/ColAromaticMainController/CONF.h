#pragma once

#include <stdint.h>

/* Values that come from the host-side configuration are baked into
   GenConfig.h so the machine and the offline analysis tools can never drift
   apart. Review any change there like code. */
#include "GenConfig.h"

/*
 * ColAromatic — firmware configuration
 * --------------------------------------
 * SINGLE SOURCE OF TRUTH for every timing, threshold and protocol constant.
 * Change values here only; the modules read them through these macros.
 *
 * Every threshold marked REQUIRES_CALIBRATION is an engineering placeholder.
 * They must be re-measured on the real machine (docs/09_test_plan.md) before
 * any claim of verified behaviour.
 *
 * Safety-relevant relationships that must stay true if you edit these:
 *   - HOST_TIMEOUT_MS  >  host keepalive period (1.0 s). If it is not, the
 *                         watchdog drops heater authority mid-roast.
 *   - LOCAL_MAX_TEMP_C >  GEN_MAX_TEMP_C (240 C) so the process limit trips
 *                         first and the controller is the backstop.
 *   - Report cadence (REPORT_PERIOD_MS) is unrelated to the interlock cadence
 *     (TEMP_INTERLOCK_PERIOD_MS): the interlock must not wait for a report.
 */

/* --- Serial links ------------------------------------------------------ */
#define SERIAL_BAUD             115200
/* readStringUntil() would otherwise block for the 1000 ms Arduino default,
   which stalls every interlock evaluation while a partial line is in flight. */
#define SERIAL_TIMEOUT_MS       50

/* HMI link on Serial1 (Mega TX1 = 18 / RX1 = 19). The ASCII line contract
   lives in LinkFrames.h and is shared verbatim with the ESP32-S3 panel. */
#define HMI_BAUD                115200
/* readStringUntil('\n') on the panel link would otherwise inherit the 1000 ms
   Arduino default and stall the interlock loop on a partial line. Commands are
   short (~24 bytes), so 30 ms is already generous at 115200 baud. */
#define HMI_LINE_TIMEOUT_MS     30

/* --- Cadences (firmware-only; process timings live in GenConfig.h) ------ */
#define REPORT_PERIOD_MS        1000   // T/C/E/H frame cadence
#define TEMP_INTERLOCK_PERIOD_MS 250    // thermocouple sampling for the local
                                        // interlock (faster than reporting)
#define COLOR_SAMPLE_PERIOD_MS  1000   // TCS3200 RGB conversion cadence
#define COLOR_WINDOW_MS         50     // legacy window constant (unused)
#define AUDIO_SAMPLE_WINDOW_MS  10     // peak-to-peak envelope window
#define FAULT_REPORT_THROTTLE_MS 1000  // minimum gap between repeats

/* --- Host watchdog (REQ-FW-002) ---------------------------------------- */
#define HOST_TIMEOUT_MS         3000   // no recognized host frame -> heater off

/* --- Emergency stop ---------------------------------------------------- */
#define ESTOP_DEBOUNCE_MS       20     // contact must be stable this long

/* --- Temperature (REQUIRES_CALIBRATION) -------------------------------- */
/* MAX6675 conversion time, datasheet maximum. Reading faster than this only
   returns the previous conversion, so the interlock cadence must not be
   shorter. */
#define MAX6675_CONVERSION_MS   220
#if TEMP_INTERLOCK_PERIOD_MS < MAX6675_CONVERSION_MS
#error "TEMP_INTERLOCK_PERIOD_MS must be >= MAX6675_CONVERSION_MS"
#endif

#define SENSOR_MIN_TEMP_C       0.0f   // MAX6675 saturates at 0 C
#define SENSOR_MAX_TEMP_C       400.0f // matches the profile validity window
#define LOCAL_MAX_TEMP_C        250.0f // on-board backstop, above 240 C
#define LOCAL_OVERTEMP_HYST_C   20.0f  // must fall this far below before re-arm

/* --- Colour -> setpoint outer loop (REQUIRES_CALIBRATION) --------------- */
/* The colour input is an uncalibrated browning proxy, not a colour
   measurement: COLOR_TARGET_RATIO must be measured on the real machine
   against a colour reference target before the automatic target means
   anything (docs/13_known_limitations.md). */
#define COLOR_TARGET_RATIO      0.45f  // red/(red+green+blue) at the target roast
#define COLOR_MIN_SUM_HZ        30.0f  // below this the sensor sees no light
#define COLOR_SETPOINT_MIN_C    150.0f // fuzzy output universe, °C
#define COLOR_SETPOINT_MAX_C    230.0f // must stay below LOCAL_MAX_TEMP_C

/* --- TCS3200 acquisition and calibration (reference defaults) ---------- */
#define CONF_COLOR_SAMPLE_COUNT      4        // readings averaged per channel
#define CONF_COLOR_PULSE_TIMEOUT_US  5000UL   // pulseIn timeout per sample
#define CONF_COLOR_SAMPLE_DELAY_MS   1        // pause between pulseIn calls
#define CONF_COLOR_FILTER_SETTLE_MS  5        // settle after S2/S3 change
#define CONF_COLOR_LED_ENABLED       1        // 1 = white LEDs on
#define CONF_COLOR_SCALING_PERCENT   20       // 20 % output scaling

/* Normalisation references, output frequency in Hz (REQUIRES_CALIBRATION). */
#define CONF_COLOR_DARK_R_HZ         2000UL
#define CONF_COLOR_DARK_G_HZ         2000UL
#define CONF_COLOR_DARK_B_HZ         2000UL
#define CONF_COLOR_BRIGHT_R_HZ       20000UL
#define CONF_COLOR_BRIGHT_G_HZ       20000UL
#define CONF_COLOR_BRIGHT_B_HZ       20000UL

/* Roast score thresholds (0 = charred, 100 = raw green bean). */
#define CONF_ROAST_RAW_SCORE         82
#define CONF_ROAST_DRYING_SCORE      65
#define CONF_ROAST_CINNAMON_SCORE    48
#define CONF_ROAST_CITY_SCORE        32
#define CONF_ROAST_FULL_CITY_SCORE   16
#define CONF_ROAST_VIENNA_SCORE      5
#define CONF_ROAST_GREEN_MARGIN      12

/* --- PID temperature control (REQUIRES_CALIBRATION) -------------------- */
/* Parallel form, gains per second:
     duty% = kp*e + ki*∫e dt - kd*dT/dt,  e = setpoint - filtered temperature
   Placeholders sized for the 2 s control period and the 30 % commissioning
   ceiling. ki is small on purpose: the drum has a long lag, and the integral
   is what overshoots if it is tuned on a cold machine. */
#define PID_KP                  1.5f  // % per °C
#define PID_KI                  0.03f // % per (°C·s)
#define PID_KD                  0.0f  // % per (°C/s)
#define PID_INTEGRAL_MIN_PCT    (-20.0f)
#define PID_INTEGRAL_MAX_PCT    100.0f

/* --- Acoustic crack detection (disabled until calibrated) -------------- */
#define AUDIO_ENABLED_DEFAULT   0
#define AUDIO_THRESHOLD_DEFAULT 0      // raw ADC peak-to-peak counts
#define AUDIO_COOLDOWN_MS       1500

/* --- BME688 ------------------------------------------------------------- */
/* 0 = software SPI on the sample wiring (CS=10, MOSI=11, MISO=12, SCK=13),
   which is what the working sensor is wired for; 1 = hardware I2C 20/21. */
#define BME_USE_I2C             0
#define ENOSE_WARMUP_MS         60000UL  // placeholder; see docs/13
#define ENOSE_I2C_ADDR_LOW      0x76
#define ENOSE_I2C_ADDR_HIGH     0x77

/* --- Actuator polarity (reference wiring) ----------------------------- */
/* SSR1/SSR2 energise on HIGH; the D8 roasting-drum relay energises on LOW.
   All outputs start OFF so nothing switches on when the controller resets. */
#define CONF_SSR1_ACTIVE_HIGH        1
#define CONF_SSR2_ACTIVE_HIGH        1
#define CONF_DRUM_RELAY_ACTIVE_HIGH  0
#define CONF_SSR1_BOOT_ON            0
#define CONF_SSR2_BOOT_ON            0
#define CONF_DRUM_RELAY_BOOT_ON      0

/* --- TB6600 + NEMA17 bean dispenser ------------------------------------ */
/* Post-roast bean dispenser, same driver/wiring as the reference. ENA is
   optional: leave it unconnected (USE_ENABLE 0) and the TB6600 stays enabled. */
#define DISPENSER_USE_MOTOR          1
#define CONF_TB6600_USE_ENABLE       0
#define CONF_TB6600_ENABLE_ACTIVE_LOW 0
#define CONF_TB6600_BOOT_ENABLE      1
#define CONF_TB6600_INVERT_DIR       0
#define CONF_TB6600_FULL_STEPS_PER_REV 200
#define CONF_TB6600_MICROSTEPS       16    // must match TB6600 DIP switches
#define DISPENSER_SPEED_SPS          800.0f  // steps/s while dispensing
#define DISPENSER_ACCEL_SPS2         1600.0f // steps/s^2
#define CONF_TB6600_MIN_PULSE_US     10

/* A slow 1-revolution test, used by the diagnostics screen if needed. */
#define CONF_TB6600_TEST_STEPS \
  (CONF_TB6600_FULL_STEPS_PER_REV * CONF_TB6600_MICROSTEPS)

/* --- HMI link (UART) --------------------------------------------------- */
/* Frame layout and the state/command contract live in LinkFrames.h; they are
   shared verbatim with the HMI sketch. The UART has no addresses, so the
   pairing handshake of the old ESP-NOW link is replaced by a plain
   proof-of-life: the panel beacons, the controller answers with state. */
#define HMI_PAIR_MAGIC          0x5A   // OP_PAIR argument: restart the link

/* --- Protocol ---------------------------------------------------------- */
#define FIRMWARE_BANNER         "# ColAromatic controller ready (Mega 2560, PROVISIONAL)"
