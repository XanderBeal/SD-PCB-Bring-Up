#include "funcs.h"
#include <Arduino.h>
#include <HardwareTimer.h>
#include <Wire.h>
#include <math.h>

namespace {
// HUB75 wiring from the STM32G474 schematic. Adafruit panel 5036 swaps
// green and blue relative to the standard HUB75 connector labels.
constexpr uint32_t kR1 = PC14;
constexpr uint32_t kG1 = PB3;  // PCB net MATRIX_B1
constexpr uint32_t kB1 = PB7;  // PCB net MATRIX_G1
constexpr uint32_t kR2 = PB5;
constexpr uint32_t kG2 = PA10; // PCB net MATRIX_B2
constexpr uint32_t kB2 = PC15; // PCB net MATRIX_G2D
constexpr uint32_t kA = PA2;
constexpr uint32_t kB = PB14;
constexpr uint32_t kC = PB2;
constexpr uint32_t kD = PB10;
constexpr uint32_t kClk = PB0;
constexpr uint32_t kLat = PB1;
constexpr uint32_t kOe = PB9;
constexpr uint32_t kMatrixPwrEn = PC9;

// Logical image, top to bottom: third panel, rotated second panel, MCU-side first panel.
uint8_t image[96][64];

void setAddress(uint8_t row) {
    digitalWrite(kA, row & 0x01);
    digitalWrite(kB, row & 0x02);
    digitalWrite(kC, row & 0x04);
    digitalWrite(kD, row & 0x08);
}

// Larger red face with 4x4 eyes and a four-pixel-thick smile.
// Keep its center at (32, 15) before rotating it across each panel seam.
bool facePixel(int x, int y) {
    const int dx = x - 32;
    if (y >= 4 && y <= 7 &&
        ((dx >= -9 && dx <= -6) || (dx >= 6 && dx <= 9))) return true;
    if (dx < -12 || dx > 12) return false;
    const int smileY = 23 - (dx * dx) / 18;
    return y >= smileY && y <= smileY + 3;
}

void buildImage() {
    for (uint8_t y = 0; y < 96; ++y) {
        for (uint8_t x = 0; x < 64; ++x) {
            // Keep both faces the same size and orientation, one across each seam.
            const int faceY = 15 + int(x) - 32;
            image[y][x] = facePixel(32 - (int(y) - 31), faceY) ||
                          facePixel(32 - (int(y) - 63), faceY);
        }
    }
}

void shiftRedPair(bool upper, bool lower) {
    digitalWrite(kR1, upper);
    digitalWrite(kG1, LOW); digitalWrite(kB1, LOW);
    digitalWrite(kR2, lower);
    digitalWrite(kG2, LOW); digitalWrite(kB2, LOW);
    digitalWrite(kClk, HIGH);
    digitalWrite(kClk, LOW);
}
} // namespace

void initDisplay() {
    // Initialize HUB75 outputs; OE is active low.
    const uint32_t displayPins[] = {kR1, kG1, kB1, kR2, kG2, kB2,
                                    kA, kB, kC, kD, kClk, kLat, kOe};
    for (uint32_t pin : displayPins) {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, pin == kOe ? HIGH : LOW);
    }
    buildImage();
    pinMode(kMatrixPwrEn, OUTPUT);
    digitalWrite(kMatrixPwrEn, HIGH);
}

void refreshDisplay() {
    // 1/16 scan. Shift from the furthest downstream panel toward the MCU.
    for (uint8_t row = 0; row < 16; ++row) {
        digitalWrite(kOe, HIGH); // blank while changing data/address
        setAddress(row);
        // Third panel: physically above the second, with the first panel's orientation.
        for (uint8_t x = 0; x < 64; ++x) {
            shiftRedPair(image[row][x], image[row + 16][x]);
        }
        // Second panel: rotated 180 degrees relative to both neighbors.
        for (uint8_t x = 0; x < 64; ++x) {
            shiftRedPair(image[63 - row][63 - x], image[47 - row][63 - x]);
        }
        // First panel: connected directly to the MCU.
        for (uint8_t x = 0; x < 64; ++x) {
            shiftRedPair(image[64 + row][x], image[80 + row][x]);
        }
        digitalWrite(kLat, HIGH);
        digitalWrite(kLat, LOW);
        digitalWrite(kOe, LOW);
        delayMicroseconds(300);
    }
    digitalWrite(kOe, HIGH);
}

void fan(int dutyCycle) {
    int frequency = 2000;
    if (dutyCycle > 100 || dutyCycle < 0) {
        dutyCycle = 100;
    }

    dutyCycle = 100 - dutyCycle; // Invert duty cycle bc low side switch

    static HardwareTimer fanTimer(TIM1);
    
    if(dutyCycle != 100) {
        fanTimer.pause();
        fanTimer.setMode(4, TIMER_OUTPUT_COMPARE_PWM2, PC5);
        fanTimer.setOverflow(frequency, HERTZ_FORMAT);
        fanTimer.setCaptureCompare(4, dutyCycle, PERCENT_COMPARE_FORMAT);
        fanTimer.resume();
        Serial.println("Fan turned on");
    } 
    else {
        fanTimer.pause();
        pinMode(PC5, OUTPUT); 
        digitalWrite(PC5, LOW);
        Serial.println("Fan turned off");
    }
}

void LED(int dutyCycle, int frequency) {
    if (dutyCycle > 100 || dutyCycle < 0|| frequency < 1) {
        dutyCycle = 100;
        frequency = 1000;
    }

    static HardwareTimer ledTimer(TIM3);
    ledTimer.pause();
    ledTimer.setMode(2, TIMER_OUTPUT_COMPARE_PWM1, PC7);
    ledTimer.setOverflow(frequency, HERTZ_FORMAT);
    ledTimer.setCaptureCompare(2, dutyCycle, PERCENT_COMPARE_FORMAT);
    ledTimer.resume();
}

float tempInternal() {
    //TMP117

    int first_8_bits;
    int second_8_bits;
    int temp_16_bits_raw;
    float tempF;

    Wire.beginTransmission(0x48);
    Wire.write(0x00); // Temperature register

    //error checking
    if (Wire.endTransmission(false) != 0) {
        Serial.println("TMP117 not responding");
        return 0;
    }
    if (Wire.requestFrom(uint8_t(0x48), size_t(2)) != 2) {
        Serial.println("TMP117 read failed");
        return 0;
    }

    //I2C sends data 8 bits at a time 
    first_8_bits = Wire.read();
    second_8_bits = Wire.read();
    temp_16_bits_raw = int16_t((uint16_t(first_8_bits) << 8) | second_8_bits);
    tempF = (temp_16_bits_raw / 128.0f) * 9.0f / 5.0f + 32.0f; //convert to C then Fahrenheit

    // serial debug
    Serial.print("Temperature Internal: ");
    Serial.print(tempF, 2); //decimal places = 2
    Serial.println(" F");
    return tempF;
}

void tempExternal() {
    //AM2320
    int address = 0x5C;
    float tempC;
    float tempF;
    float humidity;

    int first_8_bits_temp;
    int second_8_bits_temp;
    int first_8_bits_humidity;
    int second_8_bits_humidity;

    int temp_16_bits_raw;
    int humidity_16_bits_raw;

    Wire.beginTransmission(address);
    Wire.endTransmission();
    delay(2);

    Wire.beginTransmission(address);
    Wire.write(0x03); // Read registers
    Wire.write(0x00); // Humidity starts at register 0x00
    Wire.write(0x04); // Two humidity bytes followed by two temperature bytes

    //error checking
    if (Wire.endTransmission() != 0) {
        Serial.println("AM2320 not responding");
        return;
    }

    delay(2);

    // Read the response header and measurements, without CRC bytes.
    if (Wire.requestFrom(address, size_t(6)) != 6) {
        Serial.println("AM2320 read failed");
        return;
    }

    first_8_bits_humidity = Wire.read();
    second_8_bits_humidity = Wire.read();
    first_8_bits_temp = Wire.read();
    second_8_bits_temp = Wire.read();

    temp_16_bits_raw = (uint16_t(first_8_bits_temp) << 8) | second_8_bits_temp;
    tempC = (temp_16_bits_raw & 0x7FFF) / 10.0f;
  
    humidity_16_bits_raw = (uint16_t(first_8_bits_humidity) << 8) | second_8_bits_humidity;
    humidity = humidity_16_bits_raw / 10.0f;

    tempF = tempC * 9.0f / 5.0f + 32.0f; //convert to Fahrenheit

    Serial.print("External Temperature: ");
    Serial.print(tempF, 2);
    Serial.println(" F");

    Serial.print("External Humidity: ");
    Serial.print(humidity, 2);
    Serial.println(" %");
}

void readCurrent(uint8_t address, float shuntResistance) {
    // INA219: shuntResistance is the shunt resistor value in ohms.
    int first_8_bits;
    int second_8_bits;
    int shunt_16_bits_raw;
    float shuntVoltage;
    float currentAmps;

    if (shuntResistance <= 0) {
        Serial.println("Shunt resistance must be greater than zero");
        return;
    }

    Wire.beginTransmission(address);
    Wire.write(0x01); // Shunt voltage register

    //error checking
    if (Wire.endTransmission(false) != 0) {
        Serial.println("INA219 not responding");
        return;
    }
    if (Wire.requestFrom(address, size_t(2)) != 2) {
        Serial.println("INA219 read failed");
        return;
    }

    first_8_bits = Wire.read();
    second_8_bits = Wire.read();
    shunt_16_bits_raw = int16_t((uint16_t(first_8_bits) << 8) | second_8_bits);
    shuntVoltage = shunt_16_bits_raw * 0.00001f; // 10 microvolts per bit
    currentAmps = shuntVoltage / shuntResistance;

    Serial.print("Current 0x");
    Serial.print(address, HEX);
    Serial.print(": ");
    Serial.print(currentAmps, 3);
    Serial.println(" A");
}

void readMic() {
    //why no work??
    int dB_Raw = analogRead(PA1); // Read analog value from analog MIC
    int dB_Value = map(dB_Raw, 0, 4095, 0, 100); // Map the raw value to a dB scale (0-100)

    Serial.print("dB Value: ");
    Serial.println(dB_Value);
}

int readI2SMic(float thresholdDB) {
    // ICS-43434: I2S3 CK = PC10, SD = PC12, WS = PA15 (AF6).
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_SPI3_CLK_ENABLE();
    __HAL_RCC_I2S_CONFIG(RCC_I2SCLKSOURCE_SYSCLK);

    GPIO_InitTypeDef pins = {};
    pins.Mode = GPIO_MODE_AF_PP;
    pins.Pull = GPIO_NOPULL;
    pins.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    pins.Alternate = GPIO_AF6_SPI3;
    pins.Pin = GPIO_PIN_15;
    HAL_GPIO_Init(GPIOA, &pins);
    pins.Pin = GPIO_PIN_10;
    HAL_GPIO_Init(GPIOC, &pins);
    pins.Pin = GPIO_PIN_12;
    pins.Pull = GPIO_PULLDOWN; // SD is high impedance during the unused channel.
    HAL_GPIO_Init(GPIOC, &pins);

    // Restart each burst at a frame boundary; no unread data between loop calls.
    __HAL_RCC_SPI3_FORCE_RESET();
    __HAL_RCC_SPI3_RELEASE_RESET();
    I2S_HandleTypeDef mic = {};
    mic.Instance = SPI3;
    mic.Init.Mode = I2S_MODE_MASTER_RX;
    mic.Init.Standard = I2S_STANDARD_PHILIPS;
    mic.Init.DataFormat = I2S_DATAFORMAT_24B; // 24 data bits in each 32-bit slot.
    mic.Init.MCLKOutput = I2S_MCLKOUTPUT_DISABLE;
    mic.Init.AudioFreq = I2S_AUDIOFREQ_48K;
    mic.Init.CPOL = I2S_CPOL_LOW;
    if (HAL_I2S_Init(&mic) != HAL_OK) {
        Serial.println("ICS-43434 init failed");
        return 0;
    }

    // Capture about 50 ms: discard 25 ms for startup, then measure 25 ms.
    // Each frame has two 32-bit slots, stored as four uint16_t words.
    const uint16_t frames = 2400;
    const uint16_t startupFrames = 1200;
    static uint16_t data[frames * 4];

    // DMA reads the data register even while USB/SysTick interrupts run.
    // DMA1 channel 1 is dedicated to this mic; no DMA interrupt handler needed.
    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_DMAMUX1_CLK_ENABLE();
    DMA_HandleTypeDef dma = {};
    dma.Instance = DMA1_Channel1;
    dma.Init.Request = DMA_REQUEST_SPI3_RX;
    dma.Init.Direction = DMA_PERIPH_TO_MEMORY;
    dma.Init.PeriphInc = DMA_PINC_DISABLE;
    dma.Init.MemInc = DMA_MINC_ENABLE;
    dma.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    dma.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    dma.Init.Mode = DMA_NORMAL;
    dma.Init.Priority = DMA_PRIORITY_HIGH;
    if (HAL_DMA_Init(&dma) != HAL_OK) {
        Serial.println("ICS-43434 DMA init failed");
        return 0;
    }

    HAL_StatusTypeDef status = HAL_DMA_Start(&dma, uint32_t(&SPI3->DR),
                                           uint32_t(data), frames * 4);
    if (status == HAL_OK) {
        SET_BIT(SPI3->CR2, SPI_CR2_RXDMAEN);
        __HAL_I2S_ENABLE(&mic);
        status = HAL_DMA_PollForTransfer(&dma, HAL_DMA_FULL_TRANSFER, 100);
    }
    __HAL_I2S_DISABLE(&mic); // Stop clocks while the other sensors/serial run.
    CLEAR_BIT(SPI3->CR2, SPI_CR2_RXDMAEN);
    uint32_t dmaError = HAL_DMA_GetError(&dma);
    HAL_DMA_DeInit(&dma); // Also disables the channel on a timeout/error.
    if (status != HAL_OK || dmaError != HAL_DMA_ERROR_NONE) {
        Serial.print("ICS-43434 read failed: status=");
        Serial.print(int(status));
        Serial.print(" DMA error=0x");
        Serial.println(dmaError, HEX);
        return 0;
    }

    // L/R control is grounded, so this mic uses the first slot of each frame.
    // Calculate RMS across the settled samples, removing the DC offset.
    double sum = 0;
    double sumSquares = 0;
    for (uint16_t frame = startupFrames; frame < frames; frame++) {
        uint16_t index = frame * 4;
        int32_t sample = int32_t(int16_t(data[index])) * 256 + (data[index + 1] >> 8);
        sum += sample;
        sumSquares += double(sample) * sample;
    }
    const uint16_t sampleCount = frames - startupFrames;
    double mean = sum / sampleCount;
    double variance = sumSquares / sampleCount - mean * mean;
    if (variance <= 0) {
        Serial.println("I2S Mic: no signal, threshold crossed: 0");
        return 0;
    }
    float rms = sqrt(variance);

    // Datasheet: -26 dBFS at 94 dB SPL, referenced to a full-scale sine RMS.
    // 24-bit full-scale sine RMS = 8388608 / sqrt(2). Unweighted SPL estimate.
    const float fullScaleRMS = 8388608.0f / sqrtf(2.0f);
    float dBSPL = 20.0f * log10f(rms / fullScaleRMS) + 94.0f + 26.0f;
    int thresholdCrossed = (dBSPL > thresholdDB) ? 1 : 0;
    Serial.print("I2S Mic: ");
    Serial.print(dBSPL, 1);
    Serial.print(" dB SPL (estimated), threshold crossed: ");
    Serial.println(thresholdCrossed);
    return thresholdCrossed;
}

int readPIR(void) {
    // change to interupt based reading 
    int PIR_Out = digitalRead(PC8);  

    if (PIR_Out == HIGH) {
        Serial.println("Motion detected!");
    } else {
        Serial.println("No motion detected.");
    }
    return PIR_Out;
}

void tempInternalCtrlLoop() {
    float tempF = tempInternal();
    if (tempF > 80.0f || tempF == 0.0f) { //if temp is greateror TMP117 not responding
        fan(100);
    } else {
        fan(0);
    }
}
