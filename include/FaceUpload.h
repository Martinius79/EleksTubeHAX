#ifndef FACE_UPLOAD_H
#define FACE_UPLOAD_H

/*
 * Web server to manage the clock faces from a browser in the home network (add, replace, rename, delete, download).
 * Runs only after it was started on the clock and stops by itself. Does not block the clock.
 */

#include "TFTs.h"

#ifdef CLOCK_FACE_STORE

bool faceUploadStart(); // returns false if the WiFi is not connected
void faceUploadStop();
bool faceUploadActive();
bool faceUploadPageOpened(); // true after a browser loaded the page
void faceUploadLoop(); // call from the main loop

// Implemented in main.cpp: a clock face was changed, update the selection and redraw the clock.
// selectFace: clock face to show (0 = keep the current one), deletedFace: number of the deleted one (0 = none).
void clockFacesChanged(uint8_t selectFace, uint8_t deletedFace);

// Implemented in main.cpp: report the new list of clock faces to Home Assistant. Called once after several
// changes, when the web page is idle, because this blocks the clock for a few seconds.
void clockFaceListChanged();

#endif // CLOCK_FACE_STORE
#endif // FACE_UPLOAD_H
