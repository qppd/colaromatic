// ActuatorOutput.h — one digital output with configurable active level.
//
// Used for the two heater SSRs (active HIGH) and the relay module
// (active LOW). The class hides the polarity, so callers only ever say
// on() / off().

#ifndef ACTUATOR_OUTPUT_H
#define ACTUATOR_OUTPUT_H

#include <Arduino.h>

class ActuatorOutput {
 public:
  // pin        : Arduino pin driving the output
  // activeHigh : true  -> HIGH energises the load (SSR)
  //              false -> LOW  energises the load (active-low relay board)
  // bootOn     : state applied by begin()
  ActuatorOutput(uint8_t pin, bool activeHigh, bool bootOn = false);

  // Drives the inactive level first, then enables the pin, then applies the
  // boot state. Safe for active-low relays (no click on at power-up).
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
  bool    _activeHigh;
  bool    _bootOn;
  bool    _on;
};

#endif  // ACTUATOR_OUTPUT_H
