// this code is for esp32 

#include <Arduino.h>

#define RXD2 16
#define TXD2 17

unsigned long previousMillis = 0;
unsigned long interval = 3000;

void setup() {
  Serial.begin(115200);
  Serial2.begin(4800, SERIAL_8N1, RXD2, TXD2);

  randomSeed(analogRead(34));   // Random seed

  Serial.println("ESP32 Master Started");
}

void loop() {

  if (millis() - previousMillis >= interval) {
    previousMillis = millis();

    if (random(2) == 0) {
      Serial.println("Sending: LED_ON");
      Serial2.println("LED_ON");
    } else {
      Serial.println("Sending: LED_OFF");
      Serial2.println("LED_OFF");
    }

    // Next command after 2–6 seconds
    interval = random(2000, 6000);
  }

  // Read reply from UNO
  while (Serial2.available()) {
    String msg = Serial2.readStringUntil('\n');
    msg.trim();
    Serial.print("UNO: ");
    Serial.println(msg);
  }
}