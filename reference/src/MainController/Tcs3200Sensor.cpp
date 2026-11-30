// Tcs3200Sensor.cpp — TCS3200 colour sensor module.
//
// Ported from sample/tcs3200_color_sensor: the same 3-channel frequency read,
// the same normalisation (dark = 0, bright reference = 255) and the same roast
// score / stage classification. Calibration values live in CONF.h and can be
// replaced at runtime with calibrateDark() / calibrateReference().

#include "Tcs3200Sensor.h"

#include "CONF.h"
#include "PINS.h"

Tcs3200Sensor::Tcs3200Sensor()
    : _reading{0, 0, 0, 0, 0, 0, 0, "N/A", false} {
  resetCalibration();
}

void Tcs3200Sensor::begin() {
  pinMode(PIN_TCS3200_S0, OUTPUT);
  pinMode(PIN_TCS3200_S1, OUTPUT);
  pinMode(PIN_TCS3200_S2, OUTPUT);
  pinMode(PIN_TCS3200_S3, OUTPUT);
  pinMode(PIN_TCS3200_OUT, INPUT);
  pinMode(PIN_TCS3200_LED, OUTPUT);

  setFrequencyScaling(CONF_COLOR_SCALING_PERCENT);
  digitalWrite(PIN_TCS3200_LED, CONF_COLOR_LED_ENABLED ? HIGH : LOW);

  resetCalibration();
}

void Tcs3200Sensor::resetCalibration() {
  _dark[0] = CONF_COLOR_DARK_R_HZ;
  _dark[1] = CONF_COLOR_DARK_G_HZ;
  _dark[2] = CONF_COLOR_DARK_B_HZ;

  _bright[0] = CONF_COLOR_BRIGHT_R_HZ;
  _bright[1] = CONF_COLOR_BRIGHT_G_HZ;
  _bright[2] = CONF_COLOR_BRIGHT_B_HZ;
}

void Tcs3200Sensor::calibrateDark() {
  _dark[0] = readChannel(false, false);  // red filter
  _dark[1] = readChannel(true, true);    // green filter
  _dark[2] = readChannel(false, true);   // blue filter
}

void Tcs3200Sensor::calibrateReference() {
  _bright[0] = readChannel(false, false);
  _bright[1] = readChannel(true, true);
  _bright[2] = readChannel(false, true);
}

bool Tcs3200Sensor::update() {
  _reading.rawR = readChannel(false, false);
  _reading.rawG = readChannel(true, true);
  _reading.rawB = readChannel(false, true);

  _reading.valid = (_reading.rawR | _reading.rawG | _reading.rawB) != 0;

  _reading.r = normalise(_reading.rawR, _dark[0], _bright[0]);
  _reading.g = normalise(_reading.rawG, _dark[1], _bright[1]);
  _reading.b = normalise(_reading.rawB, _dark[2], _bright[2]);

  _reading.roastScore = scoreFor(_reading.r, _reading.g, _reading.b);
  _reading.stage = stageFor(_reading.r, _reading.g, _reading.b,
                            _reading.roastScore);

  return _reading.valid;
}

// Averages CONF_COLOR_SAMPLE_COUNT pulses so tumbling / uneven beans and
// ambient flicker do not dominate a single reading.
uint32_t Tcs3200Sensor::readChannel(bool s2, bool s3) {
  digitalWrite(PIN_TCS3200_S2, s2 ? HIGH : LOW);
  digitalWrite(PIN_TCS3200_S3, s3 ? HIGH : LOW);
  delay(CONF_COLOR_FILTER_SETTLE_MS);

  uint32_t total = 0;
  uint16_t valid = 0;

  for (uint16_t i = 0; i < CONF_COLOR_SAMPLE_COUNT; i++) {
    const unsigned long pulse =
        pulseIn(PIN_TCS3200_OUT, LOW, CONF_COLOR_PULSE_TIMEOUT_US);

    if (pulse > 0) {
      total += 1000000UL / (pulse * 2UL);  // low time = half a period
      valid++;
    }

    delay(CONF_COLOR_SAMPLE_DELAY_MS);
  }

  return valid ? (total / valid) : 0;
}

void Tcs3200Sensor::setFrequencyScaling(uint8_t percent) {
  // S0 / S1 truth table: HH = 100 %, HL = 20 %, LH = 2 %, LL = power down.
  if (percent >= 100) {
    digitalWrite(PIN_TCS3200_S0, HIGH);
    digitalWrite(PIN_TCS3200_S1, HIGH);
  } else if (percent >= 20) {
    digitalWrite(PIN_TCS3200_S0, HIGH);
    digitalWrite(PIN_TCS3200_S1, LOW);
  } else if (percent >= 2) {
    digitalWrite(PIN_TCS3200_S0, LOW);
    digitalWrite(PIN_TCS3200_S1, HIGH);
  } else {
    digitalWrite(PIN_TCS3200_S0, LOW);
    digitalWrite(PIN_TCS3200_S1, LOW);
  }
}

uint8_t Tcs3200Sensor::normalise(uint32_t freq, uint32_t dark,
                                 uint32_t bright) {
  if (bright <= dark || freq <= dark) {
    return 0;
  }
  if (freq >= bright) {
    return 255;
  }
  return (uint8_t)(((freq - dark) * 255UL) / (bright - dark));
}

uint8_t Tcs3200Sensor::scoreFor(uint8_t r, uint8_t g, uint8_t b) {
  // Red and green carry the strongest signal for brown roast transitions.
  const uint16_t weighted = (uint16_t)r * 5U + (uint16_t)g * 4U + b * 1U;
  return (uint8_t)((weighted * 100UL) / 2550UL);  // 0..100
}

const char* Tcs3200Sensor::stageFor(uint8_t r, uint8_t g, uint8_t b,
                                    uint8_t score) {
  (void)b;  // kept for API symmetry with the sample sketch

  if (score >= CONF_ROAST_RAW_SCORE) {
    if ((int)g >= (int)r - CONF_ROAST_GREEN_MARGIN) {
      return "RAW GREEN BEAN";
    }
    return "DRYING PHASE (Pale Yellow)";
  }
  if (score >= CONF_ROAST_DRYING_SCORE) {
    return "YELLOWING / MAILLARD START (Tan)";
  }
  if (score >= CONF_ROAST_CINNAMON_SCORE) {
    return "CINNAMON / LIGHT ROAST (First Crack)";
  }
  if (score >= CONF_ROAST_CITY_SCORE) {
    return "CITY / MEDIUM ROAST (Medium Brown)";
  }
  if (score >= CONF_ROAST_FULL_CITY_SCORE) {
    return "FULL CITY / MEDIUM-DARK (Rich Dark Brown)";
  }
  if (score >= CONF_ROAST_VIENNA_SCORE) {
    return "VIENNA / DARK ROAST (Very Dark, Oil Sheen)";
  }
  return "FRENCH / ITALIAN ROAST (Near Black)";
}
