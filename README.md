Subsections and Progress

1. test subsections
2. combine individual tests to reach a integrated board
3. Full SW and FW integration

1.1. Subsetions
    - Analog
        - Mic
        - Temp
        - Speakers

    - Sensors
        - PIR
        - ALS
        - Temp / humidity (I2C)
        - **WORKING NEEDS REWRITTEN** Mic (I2S)
    
    - Peripherials
        - **DONE** USB (STM + ESP)
        - SD card (SPI)
        - TV IR
        - Screen + PWR control
        - ESP32 Comms link (SPI)

    - Power
        - USB-C PD
        - Voltage / Current measurements
        - 3V3 Buck
        - 5V Buck
        - USB PWR ORing

    - Wireless
        - **WORKING** ESP Antenna

1.2. Hardware Software Integration Next Steps
    - Goal: 5V Buck and full hardware buildup
        - USB PD code
        - Add 5V buck (hardware)
        - Current monitor for 5V buck