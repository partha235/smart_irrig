#include <SoftwareSerial.h>
#include <DHT.h>

#define RELAY_PIN  8
#define DHT_PIN    2
#define SOIL_PIN   A0
#define DHT_TYPE   DHT11

// ESP32 sur SoftwareSerial pins 3(RX) et 4(TX)
// UNO Pin 4 (TX) → [diviseur 1kΩ+2kΩ] → ESP32 GPIO16 (RX2)
// UNO Pin 3 (RX) ← direct              ← ESP32 GPIO17 (TX2)
SoftwareSerial espSerial(3, 4); // RX=3, TX=4

DHT dht(DHT_PIN, DHT_TYPE);

bool relayState    = false;
bool autoMode      = false;
int  soilThreshold = 60;
unsigned long lastSend = 0;

void setRelay(bool on, const char* src) {
  relayState = on;
  // High Level Trigger : HIGH=ON, LOW=OFF
  digitalWrite(RELAY_PIN, on ? HIGH : LOW);
}

void setup() {
  // Pompe OFF au démarrage
  digitalWrite(RELAY_PIN, LOW);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  Serial.begin(9600);     // debug USB seulement
  espSerial.begin(4800);  // communication ESP32
  dht.begin();
  delay(2000);

  Serial.println(F("[UNO] Pret"));
  espSerial.println(F("{\"t\":0,\"h\":0,\"s\":0,\"r\":0,\"a\":0}"));
}

void loop() {
  unsigned long now = millis();

  // Lire commandes ESP32
  if (espSerial.available()) {
    String cmd = espSerial.readStringUntil('\n');
    cmd.trim();
    Serial.print(F("[CMD] ")); Serial.println(cmd);

    if      (cmd == "CMD:RELAY_ON")  { setRelay(true,  "WEB"); delay(20); espSerial.println(F("ACK:RELAY_ON")); Serial.println(F("ACK:RELAY_ON")); }
    else if (cmd == "CMD:RELAY_OFF") { setRelay(false, "WEB"); delay(20); espSerial.println(F("ACK:RELAY_OFF")); Serial.println(F("ACK:RELAY_OFF")); }
    else if (cmd == "CMD:AUTO_ON")   { autoMode = true;  delay(20); espSerial.println(F("ACK:AUTO_ON")); }
    else if (cmd == "CMD:AUTO_OFF")  { autoMode = false; delay(20); espSerial.println(F("ACK:AUTO_OFF")); }
    else if (cmd.startsWith("CMD:THRESHOLD:")) {
      soilThreshold = cmd.substring(14).toInt();
      delay(20); espSerial.println(F("ACK:THRESHOLD"));
    }
  }

  // Envoyer capteurs toutes les 5s
  if (now - lastSend >= 5000) {
    lastSend = now;

    float t = dht.readTemperature();
    float h = dht.readHumidity();
    int   s = map(analogRead(SOIL_PIN), 0, 1023, 0, 100);
    if (isnan(t) || t < -40 || t > 80)  t = -1;
    if (isnan(h) || h < 0   || h > 100) h = -1;
    s = constrain(s, 0, 100);

    espSerial.print(F("{\"t\":")); espSerial.print(t, 1);
    espSerial.print(F(",\"h\":")); espSerial.print(h, 1);
    espSerial.print(F(",\"s\":")); espSerial.print(s);
    espSerial.print(F(",\"r\":")); espSerial.print(relayState ? 1 : 0);
    espSerial.print(F(",\"a\":")); espSerial.print(autoMode   ? 1 : 0);
    espSerial.println(F("}"));

    Serial.print(F("T=")); Serial.print(t,1);
    Serial.print(F(" H=")); Serial.print(h,1);
    Serial.print(F(" S=")); Serial.print(s);
    Serial.print(F(" R=")); Serial.println(relayState?F("ON"):F("OFF"));
  }

  // Mode auto
  if (autoMode) {
    int soil = map(analogRead(SOIL_PIN), 0, 1023, 0, 100);
    if (soil < soilThreshold && !relayState)
      setRelay(true, "AUTO");
    else if (soil >= soilThreshold + 10 && relayState)
      setRelay(false, "AUTO");
  }
}
