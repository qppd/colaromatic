// Tcs3200Sensor.h — TCS3200 colour sensor module (frequency -> RGB -> roast).

#ifndef TCS3200_SENSOR_H
#define TCS3200_SENSOR_H

#include <Arduino.h>

struct Tcs3200Reading {
  uint32_t    rawR;        // measured output frequency, Hz
  uint32_t    rawG;
  uint32_t    rawB;
  uint8_t     r;           // normalised 0..255 (0 = dark, 255 = reference)
  uint8_t     g;
  uint8_t     b;
  uint8_t     roastScore;  // 0 = charred, 100 = raw green bean
  const char* stage;       // roast stage description
  bool        valid;
};

class Tcs3200Sensor {
 public:
  Tcs3200Sensor();

  // Configures pins, frequency scaling and LEDs, loads the CONF.h calibration.
  void begin();

  // Reads R, G and B, normalises them and derives the roast score.
  // Returns false if no usable pulse was seen on any channel.
  bool update();

  // Guided calibration helpers (blocking, one measurement each).
  void calibrateDark();       // point at a matte black surface
  void calibrateReference();  // point at the bright reference
  void resetCalibration();    // back to the CONF.h defaults

  const Tcs3200Reading& reading() const { return _reading; }
  const uint32_t* darkReference() const { return _dark; }
  const uint32_t* brightReference() const { return _bright; }

  static const char* stageFor(uint8_t r, uint8_t g, uint8_t b, uint8_t score);

 private:
  uint32_t readChannel(bool s2, bool s3);
  static void setFrequencyScaling(uint8_t percent);
  static uint8_t normalise(uint32_t freq, uint32_t dark, uint32_t bright);
  static uint8_t scoreFor(uint8_t r, uint8_t g, uint8_t b);

  uint32_t        _dark[3];    // 0 = R, 1 = G, 2 = B
  uint32_t        _bright[3];
  Tcs3200Reading  _reading;
};

#endif  // TCS3200_SENSOR_H
