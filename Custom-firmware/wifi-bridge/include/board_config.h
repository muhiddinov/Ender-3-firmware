#pragma once

#define SETUP_WIFI_PASSWORD "12345678"   // for the "Ender3-Setup" network, 8 characters or more
#define PRINTER_BAUD 250000   // must match BAUDRATE_2 in Marlin/Configuration.h

#ifdef BRIDGE_ESP32CAM
  // --- AI-Thinker ESP32-CAM -------------------------------------------------
  // microSD in 1-bit mode uses GPIO 14, 15 and 2.
  // GPIO 12 must stay unconnected: a high level there at power-up stops the boot.
  // GPIO 1 and 3 are also the flashing pins: unplug the printer wires before uploading.
  // The start-up log uses GPIO 1 first; then the pin is handed over to the printer.
  #define PIN_PRINTER_TX    1   // U0T -> printer RX (V4.2.2: PB11)
  #define PIN_PRINTER_RX    3   // U0R <- printer TX (V4.2.2: PB10)
  #define PIN_PRINTER_RESET -1  // no safe free pin on this board
  #define PIN_LOG_TX        1   // start-up log, 115200
  #define PIN_FLASH_LED     4
  #define HAS_CAMERA        1
  #define STORAGE_SDMMC     1
#else
  // --- ESP32-S3 DevKit ------------------------------------------------------
  // GPIO 19/20 (USB), 26-37 (flash/PSRAM) and 0/3/45/46 (boot) are avoided.
  #define PIN_PRINTER_TX    17
  #define PIN_PRINTER_RX    18  // THROUGH A 5V->3.3V DIVIDER
  #define PIN_PRINTER_RESET -1  // 21 when an NPN transistor is wired (HIGH = reset)
  #define PIN_SD_CS         -1  // 10 when an SPI microSD module is wired
  #define PIN_SD_MOSI       11
  #define PIN_SD_SCK        12
  #define PIN_SD_MISO       13
#endif
