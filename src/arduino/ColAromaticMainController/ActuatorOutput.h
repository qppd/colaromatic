#pragma once

#include <Arduino.h>

/*
 * One digital output with a configurable active level.
 *
 * Used for the two heater SSRs (active HIGH) and the active-low D8
 * roasting-drum relay. The class hides the polarity, so callers only ever
 * say on()/off() and a wiring change is a CONF.h change, not a code change.
 *
 * begin() drives the inactive level BEFORE switching the pin to OUTPUT: an
 * active-low relay would otherwise see a brief LOW on a floating pin and
 * click on at boot (reference ActuatorOutput behaviour).
 */
class ActuatorOutput {
 public:
  ActuatorOutput(uint8_t pin, bool activeHigh, bool bootOn = false);

  void begin();
  void set(bool on);
  void on() { set(true); }
  void off() { set(false); }
  void toggle() { set(!_on); }

  bool isOn() const { return _on; }
  bool isActiveHigh() const { return _activeHigh; }
  uint8_t pin() const { return _pin; }

 private:
  uint8_t _pin;
  bool _activeHigh;
  bool _bootOn;
  bool _on;
};
