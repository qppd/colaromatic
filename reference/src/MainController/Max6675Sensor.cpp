// Max6675Sensor.cpp — MAX6675 K-type thermocouple module.
//
// Ported from sample/max6675_temp_sensor. Adds an optional exponential filter
// (CONF_MAX6675_FILTER_ALPHA) and keeps an error counter for diagnostics.

#include "Max6675Sensor.h"

#include "CONF.h"
#include "PINS.h"

Max6675Sensor::Max6675Sensor()
    : _tc(PIN_MAX6675_SCK, PIN_MAX6675_CS, PIN_MAX6675_SO),
      _reading{NAN, false},
      _errorCount(0) {
}

void Max6675Sensor::begin() {
  // The MAX6675 library configures its own pins on the first read.
  _reading.celsius = NAN;
  _reading.valid   = false;
  _errorCount      = 0;
}

bool Max6675Sensor::update() {
  const double raw = _tc.readCelsius();

  if (isnan(raw)) {
    _reading.celsius = NAN;
    _reading.valid   = false;
    if (_errorCount < 0xFFFF) {
      _errorCount++;
    }
    return false;
  }

  if (CONF_MAX6675_FILTER_ALPHA < 1.0f && !isnan(_reading.celsius)) {
    _reading.celsius +=
        CONF_MAX6675_FILTER_ALPHA * ((float)raw - _reading.celsius);
  } else {
    _reading.celsius = (float)raw;
  }

  _reading.valid = true;
  return true;
}
