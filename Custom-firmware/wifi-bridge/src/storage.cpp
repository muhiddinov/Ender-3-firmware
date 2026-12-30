#include "app.h"
#include <LittleFS.h>

#ifdef STORAGE_SDMMC
// ESP32-CAM: the card slot has no "card inserted" signal, so the card is polled.
#include <SD_MMC.h>

fs::FS* storage = &SD_MMC;
static enum class Card { Mounted, Absent, Ejected } volatile card = Card::Absent;

static bool mount() { return SD_MMC.begin("/sdcard", true); }

bool storageBegin() {
  if (mount()) { card = Card::Mounted; freeBytes(); }  // the first count is slow: do it before any print
  return card == Card::Mounted;
}

bool storageReady() { return card == Card::Mounted; }

const char* storageName() {
  return card == Card::Mounted ? "sd" : card == Card::Ejected ? "ejected" : "none";
}

uint64_t freeBytes() { return storageReady() ? SD_MMC.totalBytes() - SD_MMC.usedBytes() : 0; }

bool storagePoll() {
  static uint32_t last = 0;
  if (millis() - last < 3000) return false;
  last = millis();
  Lock s(storageMutex);                                // no print can start meanwhile
  { Lock l(hostMutex); if (!closeJob()) return false; }

  if (card == Card::Mounted) {
    static DMA_ATTR uint8_t sector[512];
    if (SD_MMC.readRAW(sector, 0) || SD_MMC.readRAW(sector, 0)) return false;
    SD_MMC.end();
    card = Card::Absent;
    return false;
  }

  if (!mount()) { card = Card::Absent; return false; }         // an ejected card has been taken out
  if (card == Card::Ejected) { SD_MMC.end(); return false; }   // still in the slot
  card = Card::Mounted;
  freeBytes();
  return true;
}

const char* storageEject() {
  Lock s(storageMutex);
  Lock l(hostMutex);
  if (card != Card::Mounted) return "no SD card";
  if (!closeJob()) return "a print is running";
  SD_MMC.end();
  card = Card::Ejected;
  return nullptr;
}

#else
// ESP32-S3: SPI module if configured, otherwise internal flash. Checked at power-up only.
#include <SD.h>
#include <SPI.h>

fs::FS* storage = &LittleFS;
static bool usingSd = false, ready = false;

bool storageBegin() {
  if (PIN_SD_CS >= 0) {
    SPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
    usingSd = SD.begin(PIN_SD_CS);
  }
  if (usingSd) storage = &SD;
  ready = usingSd || LittleFS.begin(true);
  if (ready) freeBytes();
  return ready;
}
bool storageReady() { return ready; }
const char* storageName() { return !ready ? "none" : usingSd ? "sd" : "flash"; }
uint64_t freeBytes() {
  return usingSd ? SD.totalBytes() - SD.usedBytes() : LittleFS.totalBytes() - LittleFS.usedBytes();
}
bool storagePoll() { return false; }
const char* storageEject() { return "not supported on this board"; }
#endif
