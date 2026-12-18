#pragma once

#include <Arduino.h>

#include "CONF.h"
#include "LinkFrames.h"
#include "PINS.h"

/*
 * ColorSensor — TCS3200 light-to-frequency colour sensing.
 *
 * The Mega does not have an external interrupt on the reference OUT pin (27),
 * so the sensor is read with pulseIn(), exactly like the working reference
 * controller. service() performs one complete R/G/B/clear conversion every
 * COLOR_SAMPLE_PERIOD_MS; the worst case is bounded by CONF_COLOR_SAMPLE_COUNT
 * and CONF_COLOR_PULSE_TIMEOUT_US so it cannot stall the safety loop for long.
 *
 * The normalised RGB and the roast score are an uncalibrated browning proxy,
 * not a CIELAB measurement (docs/07_color_calibration.md). The raw Hz values
 * are what the host telemetry reports; the score is what the panel shows.
 */
class ColorSensor {
 public:
  void begin();
  void service(uint32_t nowMs);

  /* Force a conversion now (used by the guided calibration helpers). */
  bool update();

  uint32_t redHz() const { return _redHz; }
  uint32_t greenHz() const { return _greenHz; }
  uint32_t blueHz() const { return _blueHz; }
  uint32_t clearHz() const { return _clearHz; }

  uint8_t redNorm() const { return _r; }
  uint8_t greenNorm() const { return _g; }
  uint8_t blueNorm() const { return _b; }
  uint8_t roastScore() const { return _roastScore; }  // 0 charred .. 100 raw
  const char *stageText() const { return _stage; }
  bool valid() const { return _valid; }

  /* Guided calibration: point at a matte black surface / bright reference. */
  void calibrateDark();
  void calibrateReference();
  void resetCalibration();

 private:
  void loadCalibration();
  void saveCalibration();
  uint32_t readChannel(bool s2, bool s3);
  static void setFrequencyScaling(uint8_t percent);
  static uint8_t normalise(uint32_t freq, uint32_t dark, uint32_t bright);
  static uint8_t scoreFor(uint8_t r, uint8_t g, uint8_t b);
  static const char *stageFor(uint8_t r, uint8_t g, uint8_t b, uint8_t score);

  uint32_t _dark[3] = {CONF_COLOR_DARK_R_HZ, CONF_COLOR_DARK_G_HZ,
                       CONF_COLOR_DARK_B_HZ};
  uint32_t _bright[3] = {CONF_COLOR_BRIGHT_R_HZ, CONF_COLOR_BRIGHT_G_HZ,
                         CONF_COLOR_BRIGHT_B_HZ};

  uint32_t _redHz = 0;
  uint32_t _greenHz = 0;
  uint32_t _blueHz = 0;
  uint32_t _clearHz = 0;
  uint8_t _r = 0;
  uint8_t _g = 0;
  uint8_t _b = 0;
  uint8_t _roastScore = LINK_ROAST_SCORE_NA;
  const char *_stage = "N/A";
  bool _valid = false;
  uint32_t _lastSampleMs = 0;
};
