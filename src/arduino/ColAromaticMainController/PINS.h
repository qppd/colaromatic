#pragma once

/*
 * ColAromatic — Arduino Mega 2560 GPIO assignments
 * --------------------------------------------------
 * SINGLE SOURCE OF TRUTH. Every pin used by the firmware is named here and
 * nowhere else. The table is mirrored in docs/04_wiring_and_pinmap.md, which
 * must be updated in the same change.
 *
 * Target board: Arduino Mega 2560. The map follows the working reference
 * controller (reference/src/MainController) for the three sensors, the two
 * heater SSRs, the D8 active-low roasting-drum relay and the TB6600/NEMA17
 * bean dispenser motor. Only the pins
 * that the reference does not use (E-stop, status LED, audio, HMI UART) were
 * added, and they were chosen from Mega pins the reference leaves free.
 *
 * STATUS: PROVISIONAL. Verify each line against the actual board module and
 * the wiring harness before applying power. Changing a pin means changing
 * this file only — recompile and re-run the pre-flight checks.
 *
 * Mega constraints that drove these choices:
 *   - Hardware SPI is fixed to 50 (MISO), 51 (MOSI), 52 (SCK), 53 (SS). The
 *     MAX6675 uses 50/52/53; 51 is left free because the MAX6675 is read-only.
 *   - Hardware I2C is fixed to 20 (SDA) / 21 (SCL); the BME688 uses the
 *     sample's software-SPI wiring on 10..13 instead (same as the reference).
 *   - External interrupts are only on 2, 3, 18, 19, 20, 21. The TCS3200 OUT
 *     is on 27, so the colour sensor is read with pulseIn(), not an ISR.
 *   - Serial1 is fixed to 18 (TX1) / 19 (RX1). It carries the HMI link.
 *     Serial (USB, pins 0/1) stays the bench/service port.
 *   - Pins 0/1 belong to USB serial: never wire anything to them.
 */

/* --- MAX6675 K-type thermocouple (hardware SPI, read-only) ------------- */
#define PIN_TC_SCK          52   // hardware SPI clock
#define PIN_TC_SO           50   // module SO (data out) -> Mega MISO
#define PIN_TC_CS           53   // active low; also idles the conversion
                                 // (51/MOSI is unused by this read-only part)

/* --- TCS3200 light-to-frequency colour sensor -------------------------- */
#define PIN_TCS_S0          22   // frequency scaling select
#define PIN_TCS_S1          23   // frequency scaling select
#define PIN_TCS_S2          24   // photodiode filter select
#define PIN_TCS_S3          25   // photodiode filter select
#define PIN_TCS_OUT         27   // sensor output (square wave), read with pulseIn
#define PIN_TCS_LED         26   // on-board white LEDs

/* --- BME688 gas / environment sensor (sample software-SPI wiring) ------ */
/* Same wiring as reference/sample/bme688_temp_pres_hum_gas_sensor: CS=10,
 * SDI/MOSI=11, SDO/MISO=12, SCK=13. BME_USE_I2C=0 in CONF.h selects it. */
#define PIN_BME_CS          10   // chip select (CS)
#define PIN_BME_MOSI        11   // sensor SDI
#define PIN_BME_MISO        12   // sensor SDO
#define PIN_BME_SCK         13   // serial clock

/* Optional hardware I2C alternative (BME_USE_I2C=1 in CONF.h). On the Mega
 * this bus is fixed to 20 (SDA) / 21 (SCL). */
#define PIN_I2C_SDA         20   // fixed Mega I2C data
#define PIN_I2C_SCL         21   // fixed Mega I2C clock

/* --- Outputs ----------------------------------------------------------- */
#define PIN_SSR_HEATER      6    // heater SSR 1, active HIGH (see CONF.h)
#define PIN_SSR_HEATER_2    7    // heater SSR 2, same command, active HIGH
#define PIN_RELAY_DRUM      8    // roasting-drum DC motor relay, active LOW
                                 // (37 rpm high-torque motor, on/off only)
#define PIN_STATUS_LED      2    // status LED: heartbeat / E-stop indicator
                                 // (moved off 13, which is BME688 SCK)

/* --- Inputs ------------------------------------------------------------ */
#define PIN_ESTOP_IN        9    // E-stop dry contact to GND, active low,
                                 // internal pull-up enabled in software
#define PIN_AUDIO_IN        A0   // envelope microphone (analogue input)

/* --- TB6600 stepper driver + NEMA17 bean dispenser --------------------- */
/* Post-roast bean dispenser only. The Arduino drives the opto-isolated "+"
 * inputs (PUL+/DIR+/ENA+); the matching "-" inputs go to Arduino GND. */
#define PIN_TB6600_ENA      3    // ENA+ input (optional)
#define PIN_TB6600_DIR      4    // DIR+ input
#define PIN_TB6600_STEP     5    // PUL+ (STEP) input

/* --- HMI link ---------------------------------------------------------- */
/* Serial1 is fixed to these pins on the Mega 2560 (no pin args on AVR):
 *   TX1 = 18, RX1 = 19. Cross-wire to the panel's UART2 header:
 *     Mega TX1 (18) -> level shifter/divider -> panel UART2 RX (GPIO44)
 *     Mega RX1 (19) <- panel UART2 TX (GPIO43)  (3.3 V is enough for the Mega)
 *     GND common. Do NOT connect the panel's 5 V supply to the Mega's 5 V rail.
 * Level-shift the Mega TX line (or use a divider) before it reaches the panel RX.
 * On the Waveshare 7" the header is driven by the ESP32-S3 UART2 peripheral on
 * GPIO43/44 (as in reference/sample/uart_link_test_*); set its UART selector
 * switch to UART2 or the header is routed to the CH343 USB port. */
#define PIN_HMI_TX          18   // TX1 -> panel UART2 RX (GPIO44)
#define PIN_HMI_RX          19   // RX1 <- panel UART2 TX (GPIO43)
