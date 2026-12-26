#ifndef TFTS_H
#define TFTS_H

#define FS_NO_GLOBALS
#include <FS.h>
#include <LittleFS.h>
#include "GLOBAL_DEFINES.h"
#include <TFT_eSPI.h>
#include "ChipSelect.h"

// Clock faces can be changed at runtime (src/ClockFaceStore.cpp). BMP only.
#if defined(WEB_SETUP_PORTAL) && !defined(USE_CLK_FILES)
#define CLOCK_FACE_STORE
#endif

class TFTs : public TFT_eSPI
{
public:
  TFTs() : TFT_eSPI(), chip_select(), TFTsEnabled(false)
  {
#ifndef HARDWARE_IPSTUBE_CLOCK
    for (uint8_t digit = 0; digit < NUM_DIGITS; digit++)
      digits[digit] = 0;
#endif
  }

  // no == Do not send to TFT. yes == Send to TFT if changed. force == Send to TFT.
  enum show_t
  {
    no,
    yes,
    force
  };
  // A digit of 0xFF means blank the screen.
  const static uint8_t blanked = 255;

  uint8_t dimming = 255; // amount of dimming graphics
  uint8_t current_graphic = 1;

  void begin();
  void reinit();
  void clear();
  void showNoWifiStatus();
  void showNoMqttStatus();

  void setDigit(uint8_t digit, uint8_t value, show_t show = yes);
  uint8_t getDigit(uint8_t digit) { return digits[digit]; }

  void showAllDigits()
  {
    for (uint8_t digit = 0; digit < NUM_DIGITS; digit++)
      showDigit(digit);
  }
  void showDigit(uint8_t digit);

  // Controls the power to all displays
  void enableAllDisplays();
  void disableAllDisplays();
  void toggleAllDisplays();
  bool isEnabled() { return TFTsEnabled; }

  // Unified display controller (type selected at compile time via #ifdef inside ChipSelect).
  ChipSelect chip_select;

  const static uint8_t MAX_CLOCK_FACES = 9;
  uint8_t NumberOfClockFaces = 0;
  void LoadNextImage();
  void InvalidateImageInBuffer(); // force reload from Flash with new dimming settings
  void ProcessUpdatedDimming();

  String clockFaceToName(uint8_t clockFace);
  uint8_t nameToClockFace(String name);

#ifdef CLOCK_FACE_STORE
  // Change the clock faces at runtime. These functions return nullptr on success, otherwise an error text.
  // Upload: prepareClockFaceUpload(), write the ten files stagedImagePath(0..9), then commitClockFace().
  // The caller has to redraw the clock and update the selected clock face afterwards.
  static String stagedImagePath(uint8_t digit);
  bool isValidImage(const char *path);
  const char *prepareClockFaceUpload();
  const char *commitClockFace(uint8_t clockFace, String name); // replace, or add with NumberOfClockFaces + 1
  const char *renameClockFace(uint8_t clockFace, String name);
  const char *deleteClockFace(uint8_t clockFace); // the following clock faces move up
#endif

private:
  uint8_t digits[NUM_DIGITS];
  bool TFTsEnabled = false;

  bool FileExists(const char *path);
  int8_t CountNumberOfClockFaces();
  bool LoadImageIntoBuffer(uint8_t file_index);
  void DrawImage(uint8_t file_index);
  uint16_t read16(fs::File &f);
  uint32_t read32(fs::File &f);

#ifndef USE_CLK_FILES
  struct BmpHeader
  {
    int32_t width, height;
    uint16_t bitDepth;
    uint32_t dataOffset, lineSize;
    uint32_t paletteOffset, paletteSize;
  };
  bool readBmpHeader(fs::File &f, BmpHeader &bmp);
#endif

#ifdef CLOCK_FACE_STORE
  void recoverClockFaces();
  void discardStagedImages();
  const char *checkClockFaceName(String &name, uint8_t clockFace);
  const char *startJob(char operation, uint8_t clockFace, const String *names, uint8_t count);
  bool runJob();
#endif

  static uint16_t UnpackedImageBuffer[TFT_HEIGHT][TFT_WIDTH];
  uint8_t FileInBuffer = 255; // invalid, always load first image
  uint8_t NextFileRequired = 0;

  String patterns_str[MAX_CLOCK_FACES] = {"1", "2", "3", "4", "5", "6", "7", "8", "9"};
  void loadClockFacesNames();
};

extern TFTs tfts;

#endif // TFTS_H
