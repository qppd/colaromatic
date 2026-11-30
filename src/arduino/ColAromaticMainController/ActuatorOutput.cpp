#include "ActuatorOutput.h"

ActuatorOutput::ActuatorOutput(uint8_t pin, bool activeHigh, bool bootOn)
    : _pin(pin), _activeHigh(activeHigh), _bootOn(bootOn), _on(false) {}

void ActuatorOutput::begin() {
  /* Inactive level first, then enable the pin, then the boot state. */
  digitalWrite(_pin, _activeHigh ? LOW : HIGH);
  pinMode(_pin, OUTPUT);
  set(_bootOn);
}

void ActuatorOutput::set(bool on) {
  _on = on;
  digitalWrite(_pin, (_on == _activeHigh) ? HIGH : LOW);
}
