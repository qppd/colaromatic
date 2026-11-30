// ActuatorOutput.cpp — one digital output with configurable active level.

#include "ActuatorOutput.h"

ActuatorOutput::ActuatorOutput(uint8_t pin, bool activeHigh, bool bootOn)
    : _pin(pin), _activeHigh(activeHigh), _bootOn(bootOn), _on(false) {
}

void ActuatorOutput::begin() {
  // Set the inactive level *before* switching the pin to OUTPUT, otherwise an
  // active-low relay sees a brief LOW (floating pin) and clicks on at boot.
  digitalWrite(_pin, _activeHigh ? LOW : HIGH);
  pinMode(_pin, OUTPUT);

  set(_bootOn);
}

void ActuatorOutput::set(bool on) {
  _on = on;
  digitalWrite(_pin, (_on == _activeHigh) ? HIGH : LOW);
}
