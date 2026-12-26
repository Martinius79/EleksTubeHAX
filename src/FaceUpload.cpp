#include "FaceUpload.h"

#ifdef CLOCK_FACE_STORE

/*
 *   GET  /                      the web page (gzip)
 *   GET  /faces                 clock faces, display size and free space as JSON
 *   GET  /img?n=<10..99>        download one image
 *   POST /begin                 start an upload, removes images of an unfinished one
 *   POST /img                   one BMP file as raw request body, header "X-Digit: <0..9>"
 *   POST /commit?face=&name=    use the ten uploaded images (face = number of clock faces + 1: add)
 *   POST /rename?face=&name=
 *   POST /delete?face=
 *   POST /close                 stop the server
 *
 * All POST requests need the header "X-Clock". A browser does not let other web sites send it, so they
 * cannot change the clock faces while the server is running.
 */

#include <WiFi.h>
#include <WebServer.h>
#include "SetupPortal.h"
#include "FacesPage.h"

static const uint32_t IDLE_TIMEOUT_MS = 15UL * 60UL * 1000UL; // since the last request
static const uint32_t REPORT_DELAY_MS = 5000UL;              // since the last request
static const size_t MAX_IMAGE_BYTES = 2048UL + (TFT_WIDTH * 3UL + 3UL) * TFT_HEIGHT; // 24 bit BMP, 2 KB for the headers

static WebServer *server = nullptr;
static uint32_t lastRequestMs = 0;
static bool stopRequested = false;
static bool pageOpened = false;
static bool listChanged = false; // not reported with clockFaceListChanged() yet

static fs::File uploadFile;
static const char *uploadError = nullptr;

static void sendResult(const char *error)
{
  server->send(error ? 400 : 200, "text/plain", error ? error : "OK");
}

// Checks the header that proves that the request comes from the page of the clock.
static bool isOwnRequest()
{
  lastRequestMs = millis();
  return server->hasHeader("X-Clock") && server->header("X-Clock").length() > 0;
}

static void applyChange(uint8_t selectFace, uint8_t deletedFace)
{
  listChanged = true;
  clockFacesChanged(selectFace, deletedFace);
}

static void reportChanges()
{
  if (!listChanged)
    return;
  listChanged = false;
  clockFaceListChanged();
}

static uint8_t faceArg()
{
  const long face = server->arg("face").toInt();
  return (face >= 1 && face <= TFTs::MAX_CLOCK_FACES) ? face : 0; // 0 is rejected by the TFTs functions
}

static void handlePage()
{
  lastRequestMs = millis();
  pageOpened = true;
  server->sendHeader("Content-Encoding", "gzip");
  server->send_P(200, "text/html", (const char *)FACES_PAGE_GZ, FACES_PAGE_GZ_LEN);
}

static void handleFaces()
{
  lastRequestMs = millis();
  String json = "{\"w\":" + String(TFT_WIDTH) + ",\"h\":" + String(TFT_HEIGHT);
  json += ",\"max\":" + String(TFTs::MAX_CLOCK_FACES);
  json += ",\"current\":" + String(tfts.current_graphic);
  json += ",\"free\":" + String((uint32_t)(LittleFS.totalBytes() - LittleFS.usedBytes()));
  json += ",\"faces\":[";
  for (uint8_t i = 1; i <= tfts.NumberOfClockFaces; i++)
    json += (i > 1 ? "," : "") + jsonString(tfts.clockFaceToName(i));
  server->sendHeader("Cache-Control", "no-store");
  server->send(200, "application/json", json + "]}");
}

static void handleDownload()
{
  lastRequestMs = millis();
  const long number = server->arg("n").toInt(); // same number as in the file name
  fs::File f;
  if (number >= 10 && number <= 99)
    f = LittleFS.open("/" + String(number) + ".bmp", "r");
  if (!f)
  {
    server->send(404, "text/plain", "Not found");
    return;
  }
  server->sendHeader("Cache-Control", "no-store"); // the image can be replaced
  server->streamFile(f, "image/bmp");
  f.close();
}

// Receives the request body in small blocks. The URL parameters are not available here (WebServer library).
static void handleImageData()
{
  HTTPRaw &raw = server->raw();
  if (raw.status == RAW_START)
  {
    uploadError = nullptr;
    const String digit = server->header("X-Digit");
    if (!isOwnRequest())
      uploadError = "Not allowed";
    else if (digit.length() != 1 || digit[0] < '0' || digit[0] > '9')
      uploadError = "Invalid digit";
    else
    {
      uploadFile = LittleFS.open(TFTs::stagedImagePath(digit[0] - '0'), "w");
      if (!uploadFile)
        uploadError = "The clock's storage is full";
    }
  }
  else if (raw.status == RAW_WRITE)
  {
    if (raw.totalSize > MAX_IMAGE_BYTES)
    {
      uploadError = "The image is too large";
      server->client().stop(); // do not wait for the rest
    }
    else if (!uploadError && uploadFile.write(raw.buf, raw.currentSize) != raw.currentSize)
      uploadError = "The clock's storage is full";
  }
  else // RAW_END or RAW_ABORTED: an incomplete file is rejected by commitClockFace()
  {
    if (uploadFile)
      uploadFile.close();
  }
}

static void handleImageDone()
{
  sendResult(uploadError);
}

static void handleBegin()
{
  sendResult(isOwnRequest() ? tfts.prepareClockFaceUpload() : "Not allowed");
}

static void handleCommit()
{
  const uint8_t face = faceArg();
  const char *error = isOwnRequest() ? tfts.commitClockFace(face, server->arg("name")) : "Not allowed";
  sendResult(error);
  if (!error)
    applyChange(face, 0);
}

static void handleRename()
{
  const char *error = isOwnRequest() ? tfts.renameClockFace(faceArg(), server->arg("name")) : "Not allowed";
  sendResult(error);
  if (!error)
    applyChange(0, 0);
}

static void handleDelete()
{
  const uint8_t face = faceArg();
  const char *error = isOwnRequest() ? tfts.deleteClockFace(face) : "Not allowed";
  sendResult(error);
  if (!error)
    applyChange(0, face);
}

static void handleClose()
{
  stopRequested = isOwnRequest();
  sendResult(stopRequested ? nullptr : "Not allowed");
}

bool faceUploadStart()
{
  lastRequestMs = millis();
  if (server)
    return true; // already running, only restart the timeout
  if (WiFi.status() != WL_CONNECTED)
    return false;

  stopRequested = false;
  pageOpened = false;
  server = new WebServer(80);
  server->on("/", HTTP_GET, handlePage);
  server->on("/faces", HTTP_GET, handleFaces);
  server->on("/img", HTTP_GET, handleDownload);
  server->on("/img", HTTP_POST, handleImageDone, handleImageData);
  server->on("/begin", HTTP_POST, handleBegin);
  server->on("/commit", HTTP_POST, handleCommit);
  server->on("/rename", HTTP_POST, handleRename);
  server->on("/delete", HTTP_POST, handleDelete);
  server->on("/close", HTTP_POST, handleClose);
  static const char *headers[] = {"X-Clock", "X-Digit"};
  server->collectHeaders(headers, 2);
  server->enableDelay(false); // the main loop has its own delay
  server->begin();
  Serial.printf("Clock face web page started: http://%s/\n", WiFi.localIP().toString().c_str());
  return true;
}

void faceUploadStop()
{
  if (!server)
    return;
  server->stop();
  delete server;
  server = nullptr;
  if (uploadFile)
    uploadFile.close();
  tfts.prepareClockFaceUpload(); // removes images of an unfinished upload
  reportChanges();
  Serial.println("Clock face web page stopped.");
}

bool faceUploadActive()
{
  return server != nullptr;
}

bool faceUploadPageOpened()
{
  return pageOpened;
}

void faceUploadLoop()
{
  if (!server)
    return;
  for (uint8_t i = 0; i < 3; i++) // accepting and answering a request takes several calls
    server->handleClient();
  if (stopRequested || (millis() - lastRequestMs) > IDLE_TIMEOUT_MS)
    faceUploadStop();
  else if ((millis() - lastRequestMs) > REPORT_DELAY_MS)
    reportChanges();
}

#endif // CLOCK_FACE_STORE
