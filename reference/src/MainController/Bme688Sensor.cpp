// Bme688Sensor.cpp — BME688 temperature / pressure / humidity / gas module.
//
// Ported from sample/bme688_temp_pres_hum_gas_sensor, with the blocking
// "while (1)" failure path replaced by a status flag so the main loop can keep
// running and report the missing sensor instead of hanging.

#include "Bme688Sensor.h"

#include <Wire.h>

#include "CONF.h"
#include "PINS.h"

Bme688Sensor::Bme688Sensor()
#if BME_USE_I2C
    : _bme(&Wire)
#else
    : _bme(PIN_BME_CS, PIN_BME_MOSI, PIN_BME_MISO, PIN_BME_SCK)
#endif
      ,
      _reading{false, NAN, NAN, NAN, NAN, NAN},
      _present(false) {
}

bool Bme688Sensor::begin() {
#if BME_USE_I2C
  Wire.begin();
  _present = _bme.begin(CONF_BME_I2C_ADDRESS);
#else
  _present = _bme.begin();
#endif

  if (!_present) {
    return false;
  }

  // The driver expects the raw BME68x enum values (see CONF.h).
  _bme.setTemperatureOversampling(CONF_BME_TEMP_OVERSAMPLING);
  _bme.setHumidityOversampling(CONF_BME_HUM_OVERSAMPLING);
  _bme.setPressureOversampling(CONF_BME_PRESS_OVERSAMPLING);
  _bme.setIIRFilterSize(CONF_BME_IIR_FILTER);
  _bme.setGasHeater(CONF_BME_HEATER_TEMP_C, CONF_BME_HEATER_DURATION_MS);

  return true;
}

bool Bme688Sensor::update() {
  if (!_present) {
    _reading.valid = false;
    return false;
  }

  if (!_bme.performReading()) {
    _reading.valid = false;
    return false;
  }

  _reading.temperatureC      = _bme.temperature;
  _reading.pressureHpa       = _bme.pressure / 100.0f;
  _reading.humidityPct       = _bme.humidity;
  _reading.gasResistanceKOhm = _bme.gas_resistance / 1000.0f;
  _reading.altitudeM         = _bme.readAltitude(CONF_BME_SEALEVEL_HPA);
  _reading.valid             = true;

  return true;
}
