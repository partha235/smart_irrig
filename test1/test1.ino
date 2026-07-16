// this program is for UNO

#include <SoftwareSerial.h>

SoftwareSerial espSerial(3, 4);   // RX, TX

const int led = 13;

void setup() {

  Serial.begin(9600);
  espSerial.begin(4800);

  pinMode(led, OUTPUT);

  Serial.println("UNO Ready");
}

void loop() {

  if (espSerial.available()) {

    String cmd = espSerial.readStringUntil('\n');
    cmd.trim();

    Serial.print("Received: ");
    Serial.println(cmd);

    if (cmd == "LED_ON") {
      digitalWrite(led, HIGH);
      espSerial.println("LED is ON");
    }

    else if (cmd == "LED_OFF") {
      digitalWrite(led, LOW);
      espSerial.println("LED is OFF");
    }

    else {
      espSerial.println("Unknown Command");
    }
  }
}