/*
  RF Learn
  Reads the codes your 433MHz door sensor sends, so you can put them in door_cam/door_cam.ino (CODE_OPEN, CODE_CLOSED).

  LIBRARY (Library Manager)
    rc-switch by sui77

  WIRING (unplug USB first, remove the PIR wires)
    RXB6 +5V  -> 3V3   (NOT 5V, the data pin would output 5V)
    RXB6 GND  -> GND
    RXB6 DATA -> GPIO 14
    RXB6 ANT  -> 17.3 cm straight wire (solder it on)

  HOW TO USE
    1. Upload, open Serial Monitor at 115200, press RST
    2. Open the door      -> note the code
    3. Close the door     -> note the code (may be different, or nothing)
    4. Knock on the door  -> note the code (vibration)
    5. Repeat each one 2 or 3 times to confirm the same code comes back
*/

#include <RCSwitch.h>

const int RF_PIN = 14;
RCSwitch rf = RCSwitch();

unsigned long lastCode = 0;
unsigned long lastTime = 0;

void setup() {
  Serial.begin(115200);
  delay(1500);
  rf.enableReceive(digitalPinToInterrupt(RF_PIN));
  Serial.println();
  Serial.println("RF learn ready. Open the door, close it, then knock.");
  Serial.println("------------------------------------------------------");
}

void loop() {
  if (!rf.available()) return;

  unsigned long code = rf.getReceivedValue();
  unsigned int bits  = rf.getReceivedBitlength();
  unsigned int proto = rf.getReceivedProtocol();
  unsigned int pulse = rf.getReceivedDelay();
  rf.resetAvailable();

  if (code == 0) {
    Serial.println("Unknown signal (noise or unsupported encoding)");
    return;
  }

  // The sensor repeats each code several times per event, so only print
  // a code again if it is new or more than 1 s has passed
  unsigned long now = millis();
  if (code == lastCode && now - lastTime < 1000) return;
  lastCode = code;
  lastTime = now;

  Serial.printf("CODE: %lu   bits: %u   protocol: %u   pulse: %u us   (hex 0x%06lX)\n",
                code, bits, proto, pulse, code);
}
