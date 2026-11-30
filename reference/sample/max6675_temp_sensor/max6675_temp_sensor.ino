
#include "max6675.h"

// Arduino Mega SPI pins
#define MAX6675_SCK  52
#define MAX6675_CS   53
#define MAX6675_SO   50

MAX6675 thermocouple(MAX6675_SCK, MAX6675_CS, MAX6675_SO);

void setup() {
  Serial.begin(115200);

  Serial.println("MAX6675 Thermocouple Test");
  delay(500);
}

void loop() {

  double temperatureC = thermocouple.readCelsius();

  if (isnan(temperatureC)) {
    Serial.println("Thermocouple Error!");
  } else {
    Serial.print("Temperature: ");
    Serial.print(temperatureC);
    Serial.println(" °C");
  }

  delay(1000);
}
