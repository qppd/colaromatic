/*
 * tb660_nema17_motor.ino — standalone TB6600 + NEMA17 solo test
 * ---------------------------------------------------------------------------
 * Spins the motor one revolution clockwise, then one revolution
 * counter-clockwise, forever, and prints a status line once per second.
 *
 * Wiring (same pins as MainController):
 *   PUL+ -> D5
 *   DIR+ -> D4
 *   ENA+ -> D3
 *   PUL- / DIR- / ENA- -> Arduino GND   (common ground is mandatory)
 *   TB6600 motor supply: 9-42 V, coils on A+/A-/B+/B-
 *
 * If the motor does not turn:
 *   - unplug ENA+ (most TB6600 units are enabled when ENA is unconnected)
 *   - check the common ground between Arduino and TB6600
 *   - check the TB6600 current DIP switches (not all OFF)
 *   - check the coil pairs (A+/A- one winding, B+/B- the other)
 *
 * No library needed — plain digitalWrite() pulses.
 */

// ---------------------------------------------------------------------------
// Pins
// ---------------------------------------------------------------------------
const int PUL = 5;
const int DIR = 4;
const int ENA = 3;

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------
const int STEPS_PER_REV = 400;   // 200 = 1.8deg motor in full step, 400 = half step / 0.9deg
const int TARGET_RPM    = 25;    // target speed

// TB6600 ENA is active LOW on most units: LOW = driver enabled.
// Flip to HIGH if your unit behaves the other way round.
const int ENA_ENABLED  = LOW;
const int ENA_DISABLED = HIGH;

const unsigned int PULSE_WIDTH_US = 5;   // STEP pulse width

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
bool direction = LOW;              // LOW = CW / right, HIGH = CCW / left
unsigned long stepCounter = 0;     // steps since the last direction change
unsigned long totalSteps  = 0;     // steps since boot
unsigned long previousStepMicros = 0;
unsigned long lastStatusMs = 0;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
// Time between two STEP pulses for the requested RPM.
static unsigned long stepIntervalUs(int rpm) {
  if (rpm <= 0) {
    rpm = 1;
  }
  return 60000000UL / ((unsigned long)rpm * (unsigned long)STEPS_PER_REV);
}

// delayMicroseconds() only accepts ~16 ms on AVR, so split longer waits.
static void delayUs(unsigned long us) {
  while (us > 16000UL) {
    delay(16);
    us -= 16000UL;
  }
  delayMicroseconds((unsigned int)us);
}

// One complete step pulse (blocking). Used by the CW / CCW helpers.
void stepOnce(bool dir, int rpm) {
  const unsigned long interval = stepIntervalUs(rpm);

  digitalWrite(DIR, dir);
  delayMicroseconds(2);              // DIR setup time

  digitalWrite(PUL, HIGH);
  delayMicroseconds(PULSE_WIDTH_US);
  digitalWrite(PUL, LOW);

  if (interval > PULSE_WIDTH_US) {
    delayUs(interval - PULSE_WIDTH_US);
  }

  totalSteps++;
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
void initTB6600() {
  pinMode(PUL, OUTPUT);
  pinMode(DIR, OUTPUT);
  pinMode(ENA, OUTPUT);

  digitalWrite(PUL, LOW);
  digitalWrite(DIR, direction);
  digitalWrite(ENA, ENA_ENABLED);

  delay(10);   // let the driver settle before the first pulse
}

void setup() {
  Serial.begin(115200);
  delay(200);

  Serial.println(F("=========================================="));
  Serial.println(F(" TB6600 + NEMA17 standalone test"));
  Serial.print(F(" PUL=D"));
  Serial.print(PUL);
  Serial.print(F("  DIR=D"));
  Serial.print(DIR);
  Serial.print(F("  ENA=D"));
  Serial.println(ENA);
  Serial.print(F(" "));
  Serial.print(STEPS_PER_REV);
  Serial.print(F(" steps/rev, "));
  Serial.print(TARGET_RPM);
  Serial.println(F(" RPM, 1 rev each way"));
  Serial.println(F("=========================================="));

  initTB6600();
}

// ---------------------------------------------------------------------------
// Blocking helpers: one step per call, same idea as the original sketch.
// Call them in a loop if you prefer the simple blocking style.
// ---------------------------------------------------------------------------
void operateTB6600Cw(float targetRPM) {
  stepOnce(LOW, (int)targetRPM);     // LOW = right / CW
}

void operateTB6600Ccw(float targetRPM) {
  stepOnce(HIGH, (int)targetRPM);    // HIGH = left / CCW
}

// ---------------------------------------------------------------------------
// Non-blocking test: one step when due, direction flips after every
// STEPS_PER_REV steps. Call it as fast as possible from loop().
// ---------------------------------------------------------------------------
void operateTB6600Cw2(int targetRpm) {
  const unsigned long interval = stepIntervalUs(targetRpm);
  const unsigned long now = micros();

  if (now - previousStepMicros < interval) {
    return;
  }
  previousStepMicros = now;

  digitalWrite(PUL, HIGH);
  delayMicroseconds(PULSE_WIDTH_US);
  digitalWrite(PUL, LOW);

  stepCounter++;
  totalSteps++;

  if (stepCounter >= (unsigned long)STEPS_PER_REV) {
    stepCounter = 0;
    direction = !direction;
    digitalWrite(DIR, direction);
  }
}

// ---------------------------------------------------------------------------
// Serial status once per second
// ---------------------------------------------------------------------------
void printStatus() {
  const unsigned long now = millis();
  if (now - lastStatusMs < 1000UL) {
    return;
  }
  lastStatusMs = now;

  const unsigned long interval = stepIntervalUs(TARGET_RPM);
  const float stepsPerSecond = 1000000.0f / (float)interval;

  Serial.print(F("target "));
  Serial.print(TARGET_RPM);
  Serial.print(F(" RPM | "));
  Serial.print(stepsPerSecond, 1);
  Serial.print(F(" steps/s | dir "));
  Serial.print(direction == LOW ? F("CW ") : F("CCW"));
  Serial.print(F(" | total steps "));
  Serial.println(totalSteps);
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------
void loop() {
  operateTB6600Cw2(TARGET_RPM);
  printStatus();
}
