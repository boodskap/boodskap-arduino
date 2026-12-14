// SPDX-License-Identifier: Apache-2.0
// What "Put it on my board" tells this program once, over the USB cable: one line,
//   BOODSKAP <wifi name> <wifi password> <space address> <thing token> [<update key>]
// each value written as hex (two letters for a byte), so nothing in a password can break the line;
// an empty password is "-". The fifth value may be left out: it is the Space's public key for
// updates (spec 069), 32 bytes, so 64 letters of hex; a board without it takes no update.
// Nothing but Arduino's String is used here, so it is tested on a computer.
#pragma once
#include <Arduino.h>
#include <string.h>

struct BoardSetup {
  String wifiName;
  String wifiPassword;
  String address;
  String token;
  String updateKey;  // 64 letters of hex (lowercase), or "" when the line had none
  bool ok = false;
};

inline int boardHexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Reads one value up to the next space or the end. False when it is not hex.
inline bool boardUnhex(const char*& at, String& out) {
  out = "";
  if (at[0] == '-' && (at[1] == ' ' || at[1] == 0 || at[1] == '\r' || at[1] == '\n')) {
    at++;
    return true;
  }
  bool any = false;
  while (*at && *at != ' ' && *at != '\r' && *at != '\n') {
    int high = boardHexDigit(at[0]);
    int low = at[1] ? boardHexDigit(at[1]) : -1;
    if (high < 0 || low < 0) return false;
    out += (char)(high * 16 + low);
    at += 2;
    any = true;
  }
  return any;
}

// The setup a line carries. `ok` is false when the line is not a whole setup line.
inline BoardSetup readBoardSetup(const char* line) {
  BoardSetup setup;
  const char* at = line;
  if (strncmp(at, "BOODSKAP ", 9) != 0) return setup;
  at += 9;
  String* values[4] = {&setup.wifiName, &setup.wifiPassword, &setup.address, &setup.token};
  for (int i = 0; i < 4; i++) {
    if (!boardUnhex(at, *values[i])) return setup;
    if (i < 3) {
      if (*at != ' ') return setup;
      at++;
    }
  }
  if (at[0] == ' ' && boardHexDigit(at[1]) >= 0) {
    // A fifth value: the update key, and nothing else.
    at++;
    while (boardHexDigit(*at) >= 0) {
      char c = *at++;
      setup.updateKey += (c >= 'A' && c <= 'F') ? (char)(c - 'A' + 'a') : c;
    }
    if (setup.updateKey.length() != 64) return setup;
  }
  while (*at == '\r' || *at == '\n' || *at == ' ') at++;
  setup.ok = *at == 0 && setup.wifiName.length() > 0 && setup.address.length() > 0 && setup.token.length() > 0;
  return setup;
}

// ---------- The same line, over Bluetooth (spec 063) ----------
// A phone hands the setup line over in small pieces (a Bluetooth write holds about 20 bytes), ending
// with a new line. The pieces are put together here, so this too is tested on a computer.
// The service and its two characteristics: the phone writes pieces to SETUP, and reads or is told
// "BOODSKAP kept" or "BOODSKAP not read" on SAID.
#define BOODSKAP_BLE_SERVICE "b00d5ca9-0001-4b1e-9a57-5e7095ca9001"
#define BOODSKAP_BLE_SETUP_CHAR "b00d5ca9-0002-4b1e-9a57-5e7095ca9001"
#define BOODSKAP_BLE_SAID_CHAR "b00d5ca9-0003-4b1e-9a57-5e7095ca9001"
#define BOODSKAP_BLE_NAME "Boodskap board"
static const unsigned int BOARD_LINE_MOST = 900;

struct BoardBleLine {
  String line;
  bool tooLong = false;
  // Take one piece. True when a whole line has arrived: it is then in `whole`, without its new line.
  // What follows the new line in the same piece is the start of the next line, and is kept.
  bool feed(const char* piece, size_t length, String& whole) {
    bool arrived = false;
    for (size_t i = 0; i < length; i++) {
      char c = piece[i];
      if (c == '\n') {
        if (!tooLong && line.length() > 0) {
          whole = line;
          arrived = true;
        }
        line = "";
        tooLong = false;
        continue;
      }
      if (c == '\r') continue;
      if (line.length() >= BOARD_LINE_MOST) tooLong = true;
      else line += c;
    }
    return arrived;
  }
};
