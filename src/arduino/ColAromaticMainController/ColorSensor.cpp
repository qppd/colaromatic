#include "ColorSensor.h"

#include <EEPROM.h>

namespace {
const uint16_t kEepromMagic = 0x4341;  // 'CA'
struct ColorCalEeprom {
  uint16_t magic;
  uint8_t version;
  uint8_t reserved;
  uint32_t dark[3];
  uint32_t bright[3];
};
}  // namespace

void ColorSensor::begin() {
  pinMode(PIN_TCS_S0, OUTPUT);
  pinMode(PIN_TCS_S1, OUTPUT);
  pinMode(PIN_TCS_S2, OUTPUT);
  pinMode(PIN_TCS_S3, OUTPUT);
  pinMode(PIN_TCS_OUT, INPUT);
  pinMode(PIN_TCS_LED, OUTPUT);

  setFrequencyScaling(CONF_COLOR_SCALING_PERCENT);
  digitalWrite(PIN_TCS_LED, CONF_COLOR_LED_ENABLED ? HIGH : LOW);

  resetCalibration();
  loadCalibration();
  _lastSampleMs = 0;  // first service() converts immediately
}

void ColorSensor::service(uint32_t nowMs) {
  if (_lastSampleMs != 0 && (nowMs - _lastSampleMs) < COLOR_SAMPLE_PERIOD_MS) {
    return;
  }
  _lastSampleMs = nowMs;
  update();
}

bool ColorSensor::update() {
  _redHz = readChannel(false, false);  // 00 red
  _greenHz = readChannel(true, true);  // 11 green
  _blueHz = readChannel(false, true);  // 01 blue
  _clearHz = readChannel(true, false); // 10 clear

  _valid = (_redHz | _greenHz | _blueHz) != 0;
  _r = normalise(_redHz, _dark[0], _bright[0]);
  _g = normalise(_greenHz, _dark[1], _bright[1]);
  _b = normalise(_blueHz, _dark[2], _bright[2]);
  _roastScore = scoreFor(_r, _g, _b);
  _stage = stageFor(_r, _g, _b, _roastScore);
  return _valid;
}

void ColorSensor::resetCalibration() {
  _dark[0] = CONF_COLOR_DARK_R_HZ;
  _dark[1] = CONF_COLOR_DARK_G_HZ;
  _dark[2] = CONF_COLOR_DARK_B_HZ;
  _bright[0] = CONF_COLOR_BRIGHT_R_HZ;
  _bright[1] = CONF_COLOR_BRIGHT_G_HZ;
  _bright[2] = CONF_COLOR_BRIGHT_B_HZ;
}

void ColorSensor::calibrateDark() {
  _dark[0] = readChannel(false, false);
  _dark[1] = readChannel(true, true);
  _dark[2] = readChannel(false, true);
  saveCalibration();
}

void ColorSensor::calibrateReference() {
  _bright[0] = readChannel(false, false);
  _bright[1] = readChannel(true, true);
  _bright[2] = readChannel(false, true);
  saveCalibration();
}

void ColorSensor::loadCalibration() {
  ColorCalEeprom cal;
  EEPROM.get(0, cal);
  if (cal.magic != kEepromMagic || cal.version != 1) return;
  for (int i = 0; i < 3; i++) {
    _dark[i] = cal.dark[i];
    _bright[i] = cal.bright[i];
  }
}

void ColorSensor::saveCalibration() {
  ColorCalEeprom cal;
  cal.magic = kEepromMagic;
  cal.version = 1;
  cal.reserved = 0;
  for (int i = 0; i < 3; i++) {
    cal.dark[i] = _dark[i];
    cal.bright[i] = _bright[i];
  }
  EEPROM.put(0, cal);
}

/* Averages several pulses so tumbling / uneven beans and ambient flicker do
   not dominate a single reading. Low time is half a period. */
uint32_t ColorSensor::readChannel(bool s2, bool s3) {
  digitalWrite(PIN_TCS_S2, s2 ? HIGH : LOW);
  digitalWrite(PIN_TCS_S3, s3 ? HIGH : LOW);
  delay(CONF_COLOR_FILTER_SETTLE_MS);

  uint32_t total = 0;
  uint16_t valid = 0;
  for (uint16_t i = 0; i < CONF_COLOR_SAMPLE_COUNT; i++) {
    const unsigned long pulse =
        pulseIn(PIN_TCS_OUT, LOW, CONF_COLOR_PULSE_TIMEOUT_US);
    if (pulse > 0) {
      total += 1000000UL / (pulse * 2UL);
      valid++;
    }
    delay(CONF_COLOR_SAMPLE_DELAY_MS);
  }
  return valid ? (total / valid) : 0;
}

void ColorSensor::setFrequencyScaling(uint8_t percent) {
  /* S0 / S1 truth table: HH = 100 %, HL = 20 %, LH = 2 %, LL = power down. */
  if (percent >= 100) {
    digitalWrite(PIN_TCS_S0, HIGH);
    digitalWrite(PIN_TCS_S1, HIGH);
  } else if (percent >= 20) {
    digitalWrite(PIN_TCS_S0, HIGH);
    digitalWrite(PIN_TCS_S1, LOW);
  } else if (percent >= 2) {
    digitalWrite(PIN_TCS_S0, LOW);
    digitalWrite(PIN_TCS_S1, HIGH);
  } else {
    digitalWrite(PIN_TCS_S0, LOW);
    digitalWrite(PIN_TCS_S1, LOW);
  }
}

uint8_t ColorSensor::normalise(uint32_t freq, uint32_t dark, uint32_t bright) {
  if (bright <= dark || freq <= dark) return 0;
  if (freq >= bright) return 255;
  return (uint8_t)(((freq - dark) * 255UL) / (bright - dark));
}

uint8_t ColorSensor::scoreFor(uint8_t r, uint8_t g, uint8_t b) {
  /* Red and green carry the strongest signal for brown roast transitions. */
  const uint16_t weighted = (uint16_t)r * 5U + (uint16_t)g * 4U + b * 1U;
  return (uint8_t)((weighted * 100UL) / 2550UL);  // 0..100
}

const char *ColorSensor::stageFor(uint8_t r, uint8_t g, uint8_t b,
                                  uint8_t score) {
  (void)b;  // kept for API symmetry with the reference sketch
  if (score >= CONF_ROAST_RAW_SCORE) {
    if ((int)g >= (int)r - CONF_ROAST_GREEN_MARGIN) return "RAW GREEN BEAN";
    return "DRYING PHASE";
  }
  if (score >= CONF_ROAST_DRYING_SCORE) return "YELLOWING / MAILLARD";
  if (score >= CONF_ROAST_CINNAMON_SCORE) return "CINNAMON / LIGHT";
  if (score >= CONF_ROAST_CITY_SCORE) return "CITY / MEDIUM";
  if (score >= CONF_ROAST_FULL_CITY_SCORE) return "FULL CITY / MED-DARK";
  if (score >= CONF_ROAST_VIENNA_SCORE) return "VIENNA / DARK";
  return "FRENCH / ITALIAN";
}
