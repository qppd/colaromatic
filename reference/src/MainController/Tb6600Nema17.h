// Tb6600Nema17.h — TB6600 stepper driver + NEMA17 stepper motor.
//
// Wraps AccelStepper in DRIVER mode (STEP/DIR pulses), so motion is
// non-blocking: call run() from loop() as often as possible.
//
// ENA is optional. If CONF_TB6600_USE_ENABLE is 0 the driver is assumed to be
// permanently enabled (ENA left unconnected), which is how most TB6600 setups
// are wired.

#ifndef TB6600_NEMA17_H
#define TB6600_NEMA17_H

#include <Arduino.h>
#include <AccelStepper.h>

class Tb6600Nema17 {
 public:
  Tb6600Nema17();

  // Applies speed / acceleration / polarity from CONF.h and sets the boot
  // enable state.
  void begin();

  void enable();
  void disable();   // decelerates first, de-energises once the motor is idle
  bool isEnabled() const { return _enabled; }

  void setMaxSpeed(float stepsPerSecond);

  void moveRelative(long steps);
  void moveTo(long position);
  void stop();                        // decelerate to a stop
  void setCurrentPosition(long position);

  // Must be called continuously from loop().
  void run();

  bool isMoving() { return _stepper.isRunning(); }
  long currentPosition() { return _stepper.currentPosition(); }
  long targetPosition() { return _stepper.targetPosition(); }
  float speed() { return _stepper.speed(); }   // steps/s, signed
  float stepsPerRevolution() const;

 private:
  AccelStepper _stepper;
  bool         _enabled;
  bool         _disablePending;
};

#endif  // TB6600_NEMA17_H
