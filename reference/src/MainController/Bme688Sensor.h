// Bme688Sensor.h — BME688 temperature / pressure / humidity / gas module.

#ifndef BME688_SENSOR_H
#define BME688_SENSOR_H

#include <Arduino.h>
#include <Adafruit_BME680.h>

struct Bme688Reading {
  bool  valid;
  float temperatureC;
  float pressureHpa;
  float humidityPct;
  float gasResistanceKOhm;
  float altitudeM;
};

class Bme688Sensor {
 public:
  Bme688Sensor();

  // Configures oversampling, IIR filter and gas heater.
  // Returns false if the sensor does not answer on the bus.
  bool begin();

  // Performs one complete measurement (T, P, RH, gas) and caches the result.
  // Returns false if the sensor is missing or the reading failed.
  bool update();

  bool isPresent() const { return _present; }
  const Bme688Reading& reading() const { return _reading; }

 private:
  Adafruit_BME680 _bme;
  Bme688Reading   _reading;
  bool            _present;
};

#endif  // BME688_SENSOR_H
