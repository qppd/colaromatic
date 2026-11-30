// Tb6600Nema17.cpp — TB6600 stepper driver + NEMA17 stepper motor.

#include "Tb6600Nema17.h"

#include "CONF.h"
#include "PINS.h"

Tb6600Nema17::Tb6600Nema17()
    : _stepper(AccelStepper::DRIVER, PIN_TB6600_STEP, PIN_TB6600_DIR),
      _enabled(false),
      _disablePending(false) {
}

void Tb6600Nema17::begin() {
  _stepper.setMaxSpeed(CONF_TB6600_MAX_SPEED);
  _stepper.setAcceleration(CONF_TB6600_ACCELERATION);
  _stepper.setMinPulseWidth(CONF_TB6600_MIN_PULSE_US);

  // directionInvert, stepInvert, enableInvert
  _stepper.setPinsInverted(CONF_TB6600_INVERT_DIR != 0, false,
                           CONF_TB6600_ENABLE_ACTIVE_LOW != 0);

#if CONF_TB6600_USE_ENABLE
  _stepper.setEnablePin(PIN_TB6600_ENA);
#endif

  // enableOutputs() also configures STEP/DIR as outputs. Static constructors
  // run before the core's pin init, so this must happen here, not in the ctor.
  _stepper.enableOutputs();
  _enabled = true;

#if CONF_TB6600_USE_ENABLE
  if (!CONF_TB6600_BOOT_ENABLE) {
    _stepper.disableOutputs();
    _enabled = false;
  }
#endif

  _stepper.setCurrentPosition(0);
}

void Tb6600Nema17::enable() {
  _disablePending = false;
#if CONF_TB6600_USE_ENABLE
  _stepper.enableOutputs();
#endif
  _enabled = true;
}

void Tb6600Nema17::disable() {
#if CONF_TB6600_USE_ENABLE
  if (!_enabled) {
    return;
  }

  // Never cut torque mid-move: finish the deceleration ramp first.
  if (_stepper.isRunning()) {
    _disablePending = true;
    _stepper.stop();
    return;
  }

  _stepper.disableOutputs();
  _enabled = false;
#endif
  // Without an ENA wire the driver cannot be de-energised, so the state stays
  // "enabled" and the caller is told so by isEnabled().
}

void Tb6600Nema17::moveRelative(long steps) {
  enable();
  _stepper.move(steps);
}

void Tb6600Nema17::setMaxSpeed(float stepsPerSecond) {
  if (stepsPerSecond > 0.0f) {
    _stepper.setMaxSpeed(stepsPerSecond);
  }
}

void Tb6600Nema17::moveTo(long position) {
  enable();
  _stepper.moveTo(position);
}

void Tb6600Nema17::stop() {
  _stepper.stop();
}

void Tb6600Nema17::setCurrentPosition(long position) {
  _stepper.setCurrentPosition(position);
}

void Tb6600Nema17::run() {
  _stepper.run();

#if CONF_TB6600_USE_ENABLE
  if (_disablePending && !_stepper.isRunning()) {
    _disablePending = false;
    _stepper.disableOutputs();
    _enabled = false;
  }
#endif
}

float Tb6600Nema17::stepsPerRevolution() const {
  return (float)CONF_TB6600_FULL_STEPS_PER_REV *
         (float)CONF_TB6600_MICROSTEPS;
}
