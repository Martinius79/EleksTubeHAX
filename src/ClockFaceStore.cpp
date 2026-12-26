#include "TFTs.h"

#ifdef CLOCK_FACE_STORE

/*
 * Replace, add, rename and delete clock faces in LittleFS while the clock is running.
 *
 * A change touches many files, so it is described in a job file first. If the power fails, the job is
 * finished at the next start: the clock ends up with either the old or the new clock faces, never a mix.
 *
 *   /new0.bmp../new9.bmp  uploaded images, not used until the job is started
 *   /job.txt              "<operation> <clock face> <number of names>", followed by all new names
 *   /tmp.txt              text file being written, renamed when it is complete
 *
 * Every step of a job can be repeated. A rename in LittleFS replaces the target file in one step.
 */

static const char *JOB_FILE = "/job.txt";
static const char *TEMP_FILE = "/tmp.txt";
static const char *NAMES_FILE = "/clockfaces.txt";

static const uint8_t MAX_NAME_LENGTH = 32; // bytes

static String imagePath(uint8_t clockFace, uint8_t digit)
{
  return "/" + String(clockFace * 10 + digit) + ".bmp";
}

String TFTs::stagedImagePath(uint8_t digit)
{
  return "/new" + String(digit) + ".bmp";
}

// Writes a text file completely or not at all.
static bool writeTextFile(const char *path, const String &text)
{
  fs::File f = LittleFS.open(TEMP_FILE, "w");
  if (!f)
    return false;
  f.print(text);
  f.close();

  f = LittleFS.open(TEMP_FILE, "r"); // check the size: a full file system is only noticed when the file is closed
  const bool complete = f && f.size() == text.length();
  f.close();
  if (complete && LittleFS.rename(TEMP_FILE, path))
    return true;
  LittleFS.remove(TEMP_FILE);
  return false;
}

// Control characters or invalid UTF-8 would break the clock face list and the Home Assistant discovery.
static bool isCleanText(const String &s)
{
  uint8_t following = 0; // continuation bytes still expected
  for (size_t i = 0; i < s.length(); i++)
  {
    const uint8_t c = s[i];
    if (following > 0)
    {
      if ((c & 0xC0) != 0x80)
        return false;
      following--;
    }
    else if (c >= 0xC2 && c <= 0xDF)
      following = 1;
    else if (c >= 0xE0 && c <= 0xEF)
      following = 2;
    else if (c >= 0xF0 && c <= 0xF4)
      following = 3;
    else if (c < 0x20 || c > 0x7E)
      return false;
  }
  return following == 0;
}

const char *TFTs::checkClockFaceName(String &name, uint8_t clockFace)
{
  name.trim();
  if (name.length() == 0)
    return "The name is empty";
  if (name.length() > MAX_NAME_LENGTH)
    return "The name is too long";
  if (!isCleanText(name))
    return "The name contains invalid characters";
  for (uint8_t i = 1; i <= NumberOfClockFaces; i++)
  {
    if (i != clockFace && clockFaceToName(i) == name)
      return "The name is already used"; // Home Assistant selects the clock face by its name
  }
  return nullptr;
}

bool TFTs::isValidImage(const char *path)
{
  if (!FileExists(path))
    return false;
  fs::File f = LittleFS.open(path, "r");
  BmpHeader bmp;
  const bool valid = readBmpHeader(f, bmp);
  f.close();
  return valid;
}

void TFTs::discardStagedImages()
{
  for (uint8_t digit = 0; digit < 10; digit++)
  {
    const String path = stagedImagePath(digit);
    if (FileExists(path.c_str()))
      LittleFS.remove(path);
  }
}

// Called at startup, before the clock faces are counted.
void TFTs::recoverClockFaces()
{
  if (FileExists(JOB_FILE))
  {
    Serial.println("Finishing the interrupted clock face change...");
    if (!runJob())
      Serial.println("ERROR: clock face change could not be finished.");
    return;
  }
  discardStagedImages(); // upload that was never completed
}

const char *TFTs::prepareClockFaceUpload()
{
  if (FileExists(JOB_FILE) && !runJob())
    return "The previous change could not be finished";
  discardStagedImages();
  return nullptr;
}

const char *TFTs::commitClockFace(uint8_t clockFace, String name)
{
  if (clockFace < 1 || clockFace > NumberOfClockFaces + 1 || clockFace > MAX_CLOCK_FACES)
    return "Invalid clock face number";
  const char *error = checkClockFaceName(name, clockFace);
  if (error)
    return error;
  for (uint8_t digit = 0; digit < 10; digit++)
  {
    if (!isValidImage(stagedImagePath(digit).c_str()))
      return "An image is missing or invalid";
  }

  String names[MAX_CLOCK_FACES];
  for (uint8_t i = 1; i <= NumberOfClockFaces; i++)
    names[i - 1] = clockFaceToName(i);
  names[clockFace - 1] = name;
  return startJob('R', clockFace, names, max(clockFace, NumberOfClockFaces));
}

const char *TFTs::renameClockFace(uint8_t clockFace, String name)
{
  if (clockFace < 1 || clockFace > NumberOfClockFaces)
    return "Invalid clock face number";
  const char *error = checkClockFaceName(name, clockFace);
  if (error)
    return error;

  String names[MAX_CLOCK_FACES];
  for (uint8_t i = 1; i <= NumberOfClockFaces; i++)
    names[i - 1] = clockFaceToName(i);
  names[clockFace - 1] = name;
  return startJob('N', clockFace, names, NumberOfClockFaces);
}

const char *TFTs::deleteClockFace(uint8_t clockFace)
{
  if (clockFace < 1 || clockFace > NumberOfClockFaces)
    return "Invalid clock face number";
  if (NumberOfClockFaces == 1)
    return "The last clock face cannot be deleted";

  String names[MAX_CLOCK_FACES];
  uint8_t count = 0;
  for (uint8_t i = 1; i <= NumberOfClockFaces; i++)
  {
    if (i != clockFace)
      names[count++] = clockFaceToName(i);
  }
  return startJob('D', clockFace, names, count);
}

const char *TFTs::startJob(char operation, uint8_t clockFace, const String *names, uint8_t count)
{
  if (FileExists(JOB_FILE))
    return "The previous change is not finished";

  String job = String(operation) + " " + String(clockFace) + " " + String(count) + "\n";
  for (uint8_t i = 0; i < count; i++)
    job += names[i] + "\n";
  if (!writeTextFile(JOB_FILE, job))
    return "The clock's storage is full";

  const bool done = runJob();
  NumberOfClockFaces = CountNumberOfClockFaces();
  loadClockFacesNames();
  InvalidateImageInBuffer();
  return done ? nullptr : "The change could not be finished, restart the clock";
}

// Executes the job file. Can be repeated after an interruption at any point.
bool TFTs::runJob()
{
  fs::File f = LittleFS.open(JOB_FILE, "r");
  const String header = f.readStringUntil('\n');
  String names;
  while (f.available())
    names += f.readStringUntil('\n') + "\n";
  f.close();

  // "<operation> <clock face> <count>", both numbers have one digit (sscanf would add about 27 KB to the firmware)
  const bool complete = header.length() == 5;
  const char operation = complete ? header[0] : 0;
  const uint8_t clockFace = complete ? header[2] - '0' : 0;
  const uint8_t count = complete ? header[4] - '0' : 0;
  if (clockFace < 1 || clockFace > MAX_CLOCK_FACES || count < 1 || count > MAX_CLOCK_FACES)
  {
    Serial.println("Invalid clock face job, ignored.");
    LittleFS.remove(JOB_FILE);
    return false;
  }

  for (uint8_t digit = 0; digit < 10; digit++)
  {
    if (operation == 'R')
    {
      const String staged = stagedImagePath(digit);
      if (FileExists(staged.c_str()) && !LittleFS.rename(staged, imagePath(clockFace, digit))) // missing = already moved
        return false;
    }
    else if (operation == 'D')
    {
      // The images of the following clock faces move up one by one. The gap this leaves shows how far
      // an interrupted job got: no gap = not started, gap at the last clock face = finished.
      const uint8_t last = count + 1;
      uint8_t gap = clockFace;
      while (gap <= last && FileExists(imagePath(gap, digit).c_str()))
        gap++;
      if (gap > last)
        gap = clockFace;
      for (; gap < last; gap++)
      {
        const String next = imagePath(gap + 1, digit);
        if (FileExists(next.c_str()) && !LittleFS.rename(next, imagePath(gap, digit)))
          return false;
      }
      const String unused = imagePath(last, digit);
      if (FileExists(unused.c_str()) && !LittleFS.remove(unused))
        return false;
    }
  }

  return writeTextFile(NAMES_FILE, names) && LittleFS.remove(JOB_FILE);
}

#endif // CLOCK_FACE_STORE
