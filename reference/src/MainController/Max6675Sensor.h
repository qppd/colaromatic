// Max6675Sensor.h — MAX6675 K-type thermocouple module.

#ifndef MAX6675_SENSOR_H
#define MAX6675_SENSOR_H

#include <Arduino.h>
#include <max6675.h>

struct Max6675Reading {
  float celsius;
  bool  valid;   // false = open thermocouple / sensor not answering
};

class Max6675Sensor {
 public:
  Max6675Sensor();

  void begin();

  // Reads the thermocouple. Returns false when the reading is invalid.
  bool update();

  const Max6675Reading& reading() const { return _reading; }
  uint16_t errorCount() const { return _errorCount; }

 private:
  MAX6675         _tc;
  Max6675Reading  _reading;
  uint16_t        _errorCount;
};

#endif  // MAX6675_SENSOR_H
