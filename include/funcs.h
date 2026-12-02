#pragma once
#include <stdint.h>

void initDisplay();
void refreshDisplay();

void fan(int dutyCycle);
void LED(int dutyCycle, int frequency);

float tempInternal(void);
void tempExternal();

void tempInternalCtrlLoop();

// INA219: pass its 7-bit I2C address and shunt resistance in ohms; prints amps.
void readCurrent(uint8_t address, float shuntResistance);

void readMic();
// ICS-43434: prints estimated unweighted dB SPL; returns 1 above thresholdDB,
// otherwise 0 (also returns 0 with a diagnostic on a read failure).
int readI2SMic(float thresholdDB);

int readPIR(void);
