#include "Tb6600Nema17.h"

#include "CONF.h"
#include "PINS.h"

/* AccelStepper targets are 32-bit "long". A target this far away keeps the
   dispenser turning for many hours; stop() replaces it with the current
   position and lets the acceleration ramp bring the motor down. */
static const long kFarForward = 1000000000L;
static const long kFarReverse = -1000000000L;

Tb6600Nema17::Tb6600Nema17()
    : _stepper(AccelStepper::DRIVER, PIN_TB6600_STEP, PIN_TB6600_DIR),
      _enabled(false),
      _disablePending(false),
      _continuous(false),
      _continuousForward(true),
      _commandedSpeed(0.0f) {}

void Tb6600Nema17::begin() {
#if DISPENSER_USE_MOTOR
  _stepper.setMaxSpeed(DISPENSER_SPEED_SPS);
  _stepper.setAcceleration(DISPENSER_ACCEL_SPS2);
  _stepper.setMinPulseWidth(CONF_TB6600_MIN_PULSE_US);

  /* directionInvert, stepInvert, enableInvert */
  _stepper.setPinsInverted(CONF_TB6600_INVERT_DIR != 0, false,
                           CONF_TB6600_ENABLE_ACTIVE_LOW != 0);

#if CONF_TB6600_USE_ENABLE
  _stepper.setEnablePin(PIN_TB6600_ENA);
#endif

  /* enableOutputs() also configures STEP/DIR as outputs. Static constructors
     run before the core's pin init, so this must happen here, not in the
     constructor. */
  _stepper.enableOutputs();
  _enabled = true;

#if CONF_TB6600_USE_ENABLE
  if (!CONF_TB6600_BOOT_ENABLE) {
    _stepper.disableOutputs();
    _enabled = false;
  }
#endif

  _stepper.setCurrentPosition(0);
#endif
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
  if (!_enabled) return;

  /* Never cut torque mid-move: finish the deceleration ramp first. */
  if (_stepper.isRunning()) {
    _disablePending = true;
    _stepper.stop();
    return;
  }

  _stepper.disableOutputs();
  _enabled = false;
#endif
  /* Without an ENA wire the driver cannot be de-energised, so the state
     stays "enabled" and the caller is told so by isEnabled(). */
}

void Tb6600Nema17::moveRelative(long steps) {
  _continuous = false;
  enable();
  _stepper.move(steps);
}

void Tb6600Nema17::setMaxSpeed(float stepsPerSecond) {
  if (stepsPerSecond > 0.0f) {
    _stepper.setMaxSpeed(stepsPerSecond);
  }
}

void Tb6600Nema17::moveTo(long position) {
  _continuous = false;
  enable();
  _stepper.moveTo(position);
}

void Tb6600Nema17::startContinuous(bool forward) {
  const bool already = _continuous && (_continuousForward == forward) &&
                       _stepper.isRunning();
  if (already) return;

  _continuous = true;
  _continuousForward = forward;
  _commandedSpeed = forward ? DISPENSER_SPEED_SPS : -DISPENSER_SPEED_SPS;
  enable();
  _stepper.moveTo(forward ? kFarForward : kFarReverse);
}

void Tb6600Nema17::stop() {
  _continuous = false;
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
