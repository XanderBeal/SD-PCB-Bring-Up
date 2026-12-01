#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include "funcs.h"

float micThresholdDB;

void setup() {
    Serial.begin(115200);

    //I2C seutp
    Wire.setSDA(PC11);
    Wire.setSCL(PA8);
    Wire.begin();
    Wire.setClock(100000); // AM2320 100 kHz limit, TMP117 400 kHz limit
    //setup delay for AM2320
    delay(2000);

    //enable LED pin
    pinMode(PC7, OUTPUT);
    digitalWrite(PC7, LOW);
    micThresholdDB = 80.0f;

    //initilize analog
    pinMode(PA1, INPUT_ANALOG); // Set PA1 as analog input for the microphone
    int dB_Raw = 0;

    fan(0);   //duty cycle
}


void loop() {
    //Onboard analog mic
    //readMic();

    //Independent I2S mic
    // if (readI2SMic(micThresholdDB) == 1) {
    //     digitalWrite(PC7, HIGH);
    //     delay(100);
    //     digitalWrite(PC7, LOW);
    //     delay(100);
    // }

    //Internal temp ctrl
    tempInternalCtrlLoop();

   // tempExternal();
   // Serial.println();
    
    //PIR
    //readPIR();




    Serial.println();
}
