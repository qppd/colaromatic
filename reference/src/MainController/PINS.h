// PINS.h — single source of truth for every pin used by MainController.
//
// Target board: Arduino Mega 2560
//   (it is the only common board that carries all three sample wirings:
//    TCS3200 on 22..27, MAX6675 on 50/52/53, BME688 on 10..13 or I2C 20/21)
//
// If you rewire the hardware, change it here only — no other file hard-codes pins.

#ifndef PINS_H
#define PINS_H

// ---------------------------------------------------------------------------
// TCS3200 colour sensor  (sample: tcs3200_color_sensor.ino)
// ---------------------------------------------------------------------------
#define PIN_TCS3200_S0    22   // output-frequency scaling   S0
#define PIN_TCS3200_S1    23   // output-frequency scaling   S1
#define PIN_TCS3200_S2    24   // colour-filter select       S2
#define PIN_TCS3200_S3    25   // colour-filter select       S3
#define PIN_TCS3200_OUT   27   // sensor output (square wave)
#define PIN_TCS3200_LED   26   // on-board white LEDs

// ---------------------------------------------------------------------------
// BME688 temp / pressure / humidity / gas  (sample: bme688_..._sensor.ino)
// ---------------------------------------------------------------------------
// Software SPI wiring (used when BME_USE_I2C == 0 in CONF.h)
#define PIN_BME_CS        10   // chip select
#define PIN_BME_MOSI      11   // sensor SDI
#define PIN_BME_MISO      12   // sensor SDO
#define PIN_BME_SCK       13   // serial clock

// I2C wiring (used when BME_USE_I2C == 1 in CONF.h)
// On the Mega 2560 the hardware I2C bus is fixed to 20/21; these defines are
// informational unless you port the sketch to a board with remappable I2C.
#define PIN_BME_SDA       20
#define PIN_BME_SCL       21

// ---------------------------------------------------------------------------
// MAX6675 thermocouple  (sample: max6675_temp_sensor.ino)
// ---------------------------------------------------------------------------
#define PIN_MAX6675_SCK   52
#define PIN_MAX6675_CS    53
#define PIN_MAX6675_SO    50

// ---------------------------------------------------------------------------
// Actuator outputs
// ---------------------------------------------------------------------------
// The active level is NOT set here — see CONF_SSR*_ACTIVE_HIGH /
// CONF_RELAY_ACTIVE_HIGH in CONF.h.
#define PIN_SSR1          6    // solid-state relay 1 (heater), active HIGH
#define PIN_SSR2          7    // solid-state relay 2,          active HIGH
#define PIN_RELAY         8    // relay module (fan / pump),    active LOW

// ---------------------------------------------------------------------------
// TB6600 stepper driver + NEMA17 stepper
// ---------------------------------------------------------------------------
// The Arduino drives the opto-isolated "+" inputs (PUL+/DIR+/ENA+); the
// matching "-" inputs go to Arduino GND.
#define PIN_TB6600_ENA    3    // ENA+ input
#define PIN_TB6600_DIR    4    // DIR+ input
#define PIN_TB6600_STEP   5    // PUL+ (STEP) input

#endif  // PINS_H
