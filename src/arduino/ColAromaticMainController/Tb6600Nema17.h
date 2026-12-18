#pragma once

#include <Arduino.h>
#include <AccelStepper.h>

/*
 * TB6600 stepper driver + NEMA17 bean dispenser motor.
 *
 * Wraps AccelStepper in DRIVER mode (STEP/DIR pulses), so motion is
 * non-blocking: call run() from loop() as often as possible. This is the
 * reference implementation with one addition: startContinuous() drives the
 * dispenser towards a far target so it keeps turning until stop() is called,
 * which is what dispensing beans needs.
 *
 * ENA is optional. If CONF_TB6600_USE_ENABLE is 0 the driver is assumed to
 * be permanently enabled (ENA left unconnected), which is how most TB6600
 * setups are wired.
 */
class Tb6600Nema17 {
 public:
  Tb6600Nema17();

  /* Applies speed / acceleration / polarity from CONF.h. */
  void begin();

  void enable();
  void disable();   // decelerates first, de-energises once the motor is idle
  bool isEnabled() const { return _enabled; }

  void setMaxSpeed(float stepsPerSecond);

  void moveRelative(long steps);
  void moveTo(long position);
  void stop();                        // decelerate to a stop
  void setCurrentPosition(long position);

  /* Continuous rotation for bean dispensing. forward=true uses the
     dispense direction. */
  void startContinuous(bool forward);
  bool continuous() const { return _continuous; }
  bool continuousForward() const { return _continuousForward; }
  float commandedSpeed() const { return _commandedSpeed; }

  /* Must be called continuously from loop(). */
  void run();

  bool isMoving() { return _stepper.isRunning(); }
  long currentPosition() { return _stepper.currentPosition(); }
  long targetPosition() { return _stepper.targetPosition(); }
  float speed() { return _stepper.speed(); }   // steps/s, signed
  float stepsPerRevolution() const;

 private:
  AccelStepper _stepper;
  bool _enabled;
  bool _disablePending;
  bool _continuous;
  bool _continuousForward;
  float _commandedSpeed;
};
