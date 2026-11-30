#define LED_PIN 26
#define S0 22
#define S1 23
#define S2 24
#define S3 25
#define SENSOR_OUT 27

long redDark = 0, redGreenBean = 0;
long greenDark = 0, greenGreenBean = 0;
long blueDark = 0, blueGreenBean = 0;

// Averages 20 readings to stabilize values over tumbling/uneven beans
long readColorAvg(bool s2, bool s3) {
  digitalWrite(S2, s2);
  digitalWrite(S3, s3);
  delay(5);

  long total = 0;
  int validReadings = 0;

  for (int i = 0; i < 20; i++) {
    unsigned long pulse = pulseIn(SENSOR_OUT, LOW, 100000);
    if (pulse > 0) {
      total += (long)(1000000UL / (pulse * 2));
      validReadings++;
    }
    delay(1);
  }

  if (validReadings == 0) return 0;
  return total / validReadings;
}

void setup() {
  Serial.begin(115200);

  pinMode(S0, OUTPUT);
  pinMode(S1, OUTPUT);
  pinMode(S2, OUTPUT);
  pinMode(S3, OUTPUT);
  pinMode(SENSOR_OUT, INPUT);
  pinMode(LED_PIN, OUTPUT);

  digitalWrite(LED_PIN, HIGH);
  digitalWrite(S0, HIGH);
  digitalWrite(S1, LOW);

  delay(1000);
  Serial.println("=== STEP 1: Hold over MATTE BLACK / DARKEST ROAST (1.5 cm away)... ===");
  delay(4000);
  redDark   = readColorAvg(LOW, LOW);
  greenDark = readColorAvg(HIGH, HIGH);
  blueDark  = readColorAvg(LOW, HIGH);
  Serial.println("Dark reference saved.");

  Serial.println("=== STEP 2: Hold over RAW GREEN COFFEE BEANS (1.5 cm away)... ===");
  delay(4000);
  redGreenBean   = readColorAvg(LOW, LOW);
  greenGreenBean = readColorAvg(HIGH, HIGH);
  blueGreenBean  = readColorAvg(LOW, HIGH);
  Serial.println("Green bean reference saved.\n=== ROAST MONITORING ACTIVE ===\n");
}

void loop() {
  long rFreq = readColorAvg(LOW, LOW);
  long gFreq = readColorAvg(HIGH, HIGH);
  long bFreq = readColorAvg(LOW, HIGH);

  // Map each channel relative to Dark Roast (0) and Green Beans (255)
  int r = constrain(map(rFreq, redDark,   redGreenBean,   0, 255), 0, 255);
  int g = constrain(map(gFreq, greenDark, greenGreenBean, 0, 255), 0, 255);
  int b = constrain(map(bFreq, blueDark,  blueGreenBean,  0, 255), 0, 255);

  // Calculate Roast Score (100 = Raw Green Bean, 0 = Charcoal/French Roast)
  // Red and Green carry the strongest signal for brown roast transitions
  int roastScore = ((r * 5) + (g * 4) + (b * 1)) / 25.5;

  Serial.print("RGB ["); Serial.print(r);
  Serial.print(", "); Serial.print(g);
  Serial.print(", "); Serial.print(b);
  Serial.print("] | Roast Score: "); Serial.print(roastScore);
  Serial.print(" => ");
  Serial.println(getRoastStage(r, g, b, roastScore));

  delay(500);
}

String getRoastStage(int r, int g, int b, int score) {
  if (score >= 82) {
    if (g >= r - 12) return "RAW GREEN BEAN";
    return "DRYING PHASE (Pale Yellow)";
  }
  else if (score >= 65) {
    return "YELLOWING / MAILLARD START (Tan)";
  }
  else if (score >= 48) {
    return "CINNAMON / LIGHT ROAST (First Crack)";
  }
  else if (score >= 32) {
    return "CITY / MEDIUM ROAST (Medium Brown)";
  }
  else if (score >= 16) {
    return "FULL CITY / MEDIUM-DARK (Rich Dark Brown)";
  }
  else if (score >= 5) {
    return "VIENNA / DARK ROAST (Very Dark, Oil Sheen)";
  }
  else {
    return "FRENCH / ITALIAN ROAST (Near Black)";
  }
}
