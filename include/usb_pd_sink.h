#pragma once

#include <stdint.h>

// Board-specific, polling policy engine with interrupt-driven UCPD packets.
// Call begin after Wire.begin(), then service from the main loop.
bool beginUsbPdSink();
void serviceUsbPdSink();
bool usbPd20V3AReady();
uint16_t usbPdContractMillivolts();
uint16_t usbPdContractMilliamps();
