#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include "funcs.h"
#include "usb_pd_sink.h"

float micThresholdDB;

void setup() {
    Serial.begin(115200);

    initDisplay();

    //I2C seutp
    Wire.setSDA(PC11);
    Wire.setSCL(PA8);
    Wire.begin();
    Wire.setClock(100000); // AM2320 100 kHz limit, TMP117 400 kHz limit

    if (!beginUsbPdSink()) {
        Serial.println("USB PD: TCPP03 or UCPD initialization failed");
    }
    // Keep the AM2320 startup delay while servicing USB PD negotiation.
    const uint32_t startupMs = millis();
    while (millis() - startupMs < 2000) {
        serviceUsbPdSink();
        delay(1);
    }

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
    serviceUsbPdSink();
    refreshDisplay();
    //Onboard analog mic
    //readMic();

    //Independent I2S mic
    // if (readI2SMic(micThresholdDB) == 1) {
    //     digitalWrite(PC7, HIGH);
    //     delay(100);
    //     digitalWrite(PC7, LOW);
    //     delay(100);
    // }

    // Keep the display refresh rate high; sample the temperature once per second.
    // tempInternalCtrlLoop();

   // tempExternal();
   // Serial.println();
    
    //PIR
    //readPIR();


}
