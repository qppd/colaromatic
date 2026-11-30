// CONF.h — every tunable setting of MainController in one place.
//
// Nothing here touches hardware pins (see PINS.h) and nothing here is used by
// more than one module without a clear reason.

#ifndef CONF_H
#define CONF_H

// ===========================================================================
// Serial monitor / reporting
// ===========================================================================
#define CONF_SERIAL_BAUD             115200UL
#define CONF_REPORT_INTERVAL_MS      1000UL   // full sensor report every 1 s
#define CONF_LOOP_DELAY_MS           5        // idle delay between loop passes

// ===========================================================================
// BME688 — temperature / pressure / humidity / gas
// ===========================================================================
#define BME_USE_I2C                  0        // 0 = software SPI (sample wiring), 1 = I2C

#define CONF_BME_I2C_ADDRESS         0x77     // 0x77 = primary, 0x76 = secondary
#define CONF_BME_SEALEVEL_HPA        1013.25f // sea-level pressure for altitude

// Oversampling values are the raw BME680_xxx enum numbers:
//   0 = NONE, 1 = 1X, 2 = 2X, 3 = 4X, 4 = 8X, 5 = 16X
#define CONF_BME_TEMP_OVERSAMPLING   4        // BME680_OS_8X
#define CONF_BME_HUM_OVERSAMPLING    1        // BME680_OS_2X
#define CONF_BME_PRESS_OVERSAMPLING  2        // BME680_OS_4X

// IIR filter: 0 = OFF, 1 = 1, 2 = 3, 3 = 7, 4 = 15, 5 = 31, 6 = 63, 7 = 127
#define CONF_BME_IIR_FILTER          2        // BME680_FILTER_SIZE_3

#define CONF_BME_HEATER_TEMP_C       320      // gas heater temperature, °C
#define CONF_BME_HEATER_DURATION_MS  150      // gas heater duration, ms

// ===========================================================================
// MAX6675 thermocouple
// ===========================================================================
// Exponential smoothing on the reported temperature:
//   1.0 = no filtering (raw reading), 0.1 = heavy smoothing.
// The MAX6675 needs ~220 ms between conversions, so one read per report is fine.
#define CONF_MAX6675_FILTER_ALPHA    1.0f

// ===========================================================================
// TCS3200 colour sensor
// ===========================================================================
#define CONF_COLOR_SAMPLE_COUNT      8        // readings averaged per channel
#define CONF_COLOR_PULSE_TIMEOUT_US  20000UL  // pulseIn timeout per sample
#define CONF_COLOR_SAMPLE_DELAY_MS   2        // pause between pulseIn calls
#define CONF_COLOR_FILTER_SETTLE_MS  5        // settle time after S2/S3 change

#define CONF_COLOR_LED_ENABLED       1        // 1 = white LEDs on, 0 = off

// Output-frequency scaling: 100 = 100 %, 20 = 20 %, 2 = 2 %, 0 = power down.
#define CONF_COLOR_SCALING_PERCENT   20

// --- Calibration references (output frequency in Hz) -----------------------
// 0 % reflectance / darkest surface the sensor will see.
#define CONF_COLOR_DARK_R_HZ         2000UL
#define CONF_COLOR_DARK_G_HZ         2000UL
#define CONF_COLOR_DARK_B_HZ         2000UL

// 100 % reference (raw green bean / white card) for this lighting setup.
#define CONF_COLOR_BRIGHT_R_HZ       20000UL
#define CONF_COLOR_BRIGHT_G_HZ       20000UL
#define CONF_COLOR_BRIGHT_B_HZ       20000UL

// Set to 1 to replace the defaults above with a guided measurement at boot.
#define CONF_COLOR_CALIBRATE_ON_BOOT 0
#define CONF_COLOR_CAL_HOLD_S        5        // countdown per calibration step

// --- Roast score thresholds (0 = charred, 100 = raw green bean) ------------
#define CONF_ROAST_RAW_SCORE         82
#define CONF_ROAST_DRYING_SCORE      65
#define CONF_ROAST_CINNAMON_SCORE    48
#define CONF_ROAST_CITY_SCORE        32
#define CONF_ROAST_FULL_CITY_SCORE   16
#define CONF_ROAST_VIENNA_SCORE      5

// "Green" test: green channel within this many points below red still counts
// as a raw bean (otherwise the sample is reported as drying).
#define CONF_ROAST_GREEN_MARGIN      12

// ===========================================================================
// Actuator outputs — SSR1 + SSR2 (active HIGH) + relay (active LOW)
// ===========================================================================
#define CONF_SSR1_ACTIVE_HIGH        1        // 1 = HIGH energises SSR1
#define CONF_SSR2_ACTIVE_HIGH        1        // 1 = HIGH energises SSR2
#define CONF_RELAY_ACTIVE_HIGH       0        // 0 = LOW energises the relay board

// State applied at boot. All default to OFF so nothing switches on by
// accident when the controller resets mid-run.
#define CONF_SSR1_BOOT_ON            0
#define CONF_SSR2_BOOT_ON            0
#define CONF_RELAY_BOOT_ON           0

// Serial commands (type HELP in the Serial Monitor):
//   SSR1:ON   SSR1:OFF
//   SSR2:ON   SSR2:OFF
//   RELAY:ON  RELAY:OFF
//   MOTOR:<steps>  MOTOR:ABS:<steps>  MOTOR:STOP  MOTOR:ZERO
//   MOTOR:ENABLE   MOTOR:DISABLE      MOTOR:STATUS
#define CONF_SERIAL_COMMANDS         1
#define CONF_CMD_TIMEOUT_MS          100      // readStringUntil() timeout

// ===========================================================================
// TB6600 stepper driver + NEMA17 stepper
// ===========================================================================
// TB6600 is enabled by default when ENA is left unconnected, which is the
// most reliable setup. Set USE_ENABLE to 1 only if ENA+ is wired and the
// driver really needs the signal; then pick the active level below.
#define CONF_TB6600_USE_ENABLE        0
#define CONF_TB6600_ENABLE_ACTIVE_LOW 0      // only used when USE_ENABLE = 1
#define CONF_TB6600_BOOT_ENABLE       1      // only used when USE_ENABLE = 1
#define CONF_TB6600_INVERT_DIR        0      // 1 = flip the rotation direction

#define CONF_TB6600_FULL_STEPS_PER_REV 200   // 1.8 deg NEMA17
#define CONF_TB6600_MICROSTEPS         16    // must match the TB6600 DIP switches

#define CONF_TB6600_MAX_SPEED          1000.0f   // steps/s
#define CONF_TB6600_ACCELERATION       2000.0f   // steps/s^2
#define CONF_TB6600_MIN_PULSE_US       10        // STEP pulse width, microseconds

// MOTOR:TEST moves this many steps forward, then the same amount back.
#define CONF_TB6600_TEST_STEPS \
  (CONF_TB6600_FULL_STEPS_PER_REV * CONF_TB6600_MICROSTEPS)

#endif  // CONF_H
