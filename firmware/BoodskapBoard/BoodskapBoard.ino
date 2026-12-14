// SPDX-License-Identifier: Apache-2.0
// The program "Put it on my board" writes to an ESP32 or ESP8266. It is built once for each board and
// sensor (firmware/build.sh), so nobody needs the Arduino app: the page writes it over USB, then tells
// it the Wi-Fi's name and password, the Space's address and the Thing's token in one line (see
// BoardSetup.h). They are kept on the board, and go nowhere else. From then on it sends every 5 seconds.
//
// With the Space's update key in that line (spec 069) it also takes a new program the Space sends:
// only one signed by that Space's firmware key, fetched over HTTPS as this Thing, written beside the
// running one, checked against the signed SHA-256 and only then started. It says which program it is
// ("firmware", -DBOODSKAP_FIRMWARE_VERSION=1.2.0) and how often it has started ("reboots") with every
// message. On an ESP32 a new program is on trial until the Space accepted a message from it: with none
// in 5 minutes it asks the boot loader for the program before (which the boot loader does when it was
// built with rollback; the one arduino-cli puts into the merged image for esp32:esp32:esp32 is, in
// core 3.3). An ESP8266 has one program and no way back.
//
// Built with one of: -DBOODSKAP_SENSOR_DHT22, -DBOODSKAP_SENSOR_DHT11, or neither (no sensor: it
// sends how strong the Wi-Fi is). The sensor's data wire is on GPIO 4 (D2 on a NodeMCU).
#include <Boodskap.h>
#include "BoardSetup.h"

#if defined(ESP32)
#include <Preferences.h>
#include <esp_ota_ops.h>
// A new program is called good further down, when the Space accepted a message from it. The ESP32
// core would call it good the moment it starts unless it is told to leave that to the program.
extern "C" bool verifyRollbackLater() { return true; }
#else
#include <EEPROM.h>
#endif

#if defined(BOODSKAP_SENSOR_DHT22)
#include <DHT.h>
DHT dht(4, DHT22);
#define BOODSKAP_HAS_DHT
#elif defined(BOODSKAP_SENSOR_DHT11)
#include <DHT.h>
DHT dht(4, DHT11);
#define BOODSKAP_HAS_DHT
#endif

// With -DBOODSKAP_BLE_SETUP on an ESP32 the same line is also taken over Bluetooth, from the phone
// app, while the board has no setup yet. It needs more room than the usual layout of the board's
// memory gives, so it is built only where that was chosen (see firmware/build.sh).
#if defined(ESP32) && defined(BOODSKAP_BLE_SETUP)
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#define BOODSKAP_HAS_BLE
#endif

// Which program this is: sent with every message as "program_version", so the apps can show it.
#define BOODSKAP_BOARD_VERSION 2

// Which build of it this is, as updates name it: sent with every message as "firmware". Set it when
// building, without quotes: -DBOODSKAP_FIRMWARE_VERSION=1.2.0 (firmware/build.sh does).
#ifndef BOODSKAP_FIRMWARE_VERSION
#define BOODSKAP_FIRMWARE_VERSION 1.0.0
#endif
#define BOODSKAP_TEXT_OF(words) #words
#define BOODSKAP_TEXT(words) BOODSKAP_TEXT_OF(words)

// How long a new program has to get a message accepted before the board goes back to the one before.
static const unsigned long TRIAL_MS = 5UL * 60UL * 1000UL;

static const unsigned int LINE_MOST = 900;
static BoardSetup board;
static Boodskap* thing = nullptr;
static String incoming;
static unsigned long lastSent = 0;
static bool clockSet = false;
static unsigned long starts = 0;
#if defined(ESP32)
static bool onTrial = false;
#endif

// ---------- The setup line, kept on the board ----------
static void keep(const String& line) {
#if defined(ESP32)
  Preferences kept;
  kept.begin("boodskap", false);
  kept.putString("setup", line);
  kept.end();
#else
  EEPROM.begin(1024);
  unsigned int length = line.length() > LINE_MOST ? LINE_MOST : line.length();
  EEPROM.write(0, 0xB5);
  EEPROM.write(1, length & 0xff);
  EEPROM.write(2, length >> 8);
  for (unsigned int i = 0; i < length; i++) EEPROM.write(3 + i, line[i]);
  EEPROM.commit();
  EEPROM.end();
#endif
}

static String kept() {
  String line;
#if defined(ESP32)
  Preferences store;
  store.begin("boodskap", true);
  line = store.getString("setup", "");
  store.end();
#else
  EEPROM.begin(1024);
  if (EEPROM.read(0) == 0xB5) {
    unsigned int length = EEPROM.read(1) | (EEPROM.read(2) << 8);
    if (length <= LINE_MOST) {
      line.reserve(length);
      for (unsigned int i = 0; i < length; i++) line += (char)EEPROM.read(3 + i);
    }
  }
  EEPROM.end();
#endif
  return line;
}

// How many times this board has started, kept where the setup line is kept. It only grows: a Space
// that sees it grow fast knows a program keeps falling over.
static unsigned long countStart() {
  unsigned long count = 0;
#if defined(ESP32)
  Preferences store;
  store.begin("boodskap", false);
  count = store.getULong("starts", 0) + 1;
  store.putULong("starts", count);
  store.end();
#else
  // Behind the setup line, which ends before byte 903.
  EEPROM.begin(1024);
  if (EEPROM.read(1016) == 0xB6) {
    for (int i = 0; i < 4; i++) count |= (unsigned long)EEPROM.read(1017 + i) << (8 * i);
  }
  count++;
  EEPROM.write(1016, 0xB6);
  for (int i = 0; i < 4; i++) EEPROM.write(1017 + i, (count >> (8 * i)) & 0xff);
  EEPROM.commit();
  EEPROM.end();
#endif
  return count;
}

// An update that was not taken: said on the cable, for whoever is looking.
static void updateProblem(const char* why) {
  Serial.print("BOODSKAP update not taken: ");
  Serial.println(why);
}

// Start with this setup: join the Wi-Fi and get ready to send as the Thing.
static void use(const BoardSetup& setup) {
  board = setup;
  if (thing) delete thing;
  thing = new Boodskap(board.address.c_str(), board.token.c_str());
  thing->setFirmware(BOODSKAP_TEXT(BOODSKAP_FIRMWARE_VERSION));
  // With the Space's update key the board takes the programs that Space signed, and no others.
  // Without one it never asks for an update.
  uint8_t updateKey[32];
  if (boodskapUpdateKeyHex(board.updateKey.c_str(), updateKey)) {
    thing->onUpdateProblem(updateProblem);
    thing->onUpdate(updateKey);
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(board.wifiName.c_str(), board.wifiPassword.c_str());
  clockSet = false;
}

// A line from the computer: the setup line is kept and answered; anything else is not for us.
static void heard(const String& line) {
  if (!line.startsWith("BOODSKAP ")) return;
  BoardSetup setup = readBoardSetup(line.c_str());
  if (!setup.ok) {
    Serial.println("BOODSKAP not read");
    return;
  }
  keep(line);
  Serial.println("BOODSKAP kept");
  use(setup);
}

#if defined(BOODSKAP_HAS_BLE)
static BoardBleLine bleLine;
static BLECharacteristic* bleSaid = nullptr;
static String bleWhole;
static volatile bool bleHasLine = false;
static bool bleOn = false;

// A piece from the phone. The line is used in loop(), not here: this runs inside the Bluetooth task.
class BleSetupPieces : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* characteristic) override {
    String piece = characteristic->getValue().c_str();
    String whole;
    if (bleLine.feed(piece.c_str(), piece.length(), whole)) {
      bleWhole = whole;
      bleHasLine = true;
    }
  }
};

static void bleStart() {
  BLEDevice::init(BOODSKAP_BLE_NAME);
  BLEServer* server = BLEDevice::createServer();
  BLEService* service = server->createService(BOODSKAP_BLE_SERVICE);
  BLECharacteristic* pieces = service->createCharacteristic(BOODSKAP_BLE_SETUP_CHAR, BLECharacteristic::PROPERTY_WRITE);
  pieces->setCallbacks(new BleSetupPieces());
  bleSaid = service->createCharacteristic(BOODSKAP_BLE_SAID_CHAR, BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  bleSaid->setValue("BOODSKAP waiting for its setup");
  service->start();
  BLEDevice::getAdvertising()->addServiceUUID(BOODSKAP_BLE_SERVICE);
  BLEDevice::startAdvertising();
  bleOn = true;
}

// The line the phone handed over: kept and used like the cable's, then Bluetooth is switched off
// (the Wi-Fi needs the radio, and a board that has its setup takes no other).
static void bleLoop() {
  if (!bleOn || !bleHasLine) return;
  bleHasLine = false;
  BoardSetup setup = readBoardSetup(bleWhole.c_str());
  bleSaid->setValue(setup.ok ? "BOODSKAP kept" : "BOODSKAP not read");
  bleSaid->notify();
  if (!setup.ok) return;
  keep(bleWhole);
  delay(600);
  BLEDevice::deinit(true);
  bleOn = false;
  use(setup);
}
#endif

void setup() {
  Serial.begin(115200);
  starts = countStart();
#if defined(ESP32)
  // Was this program just written by an update, and not yet called good? Then it is on trial.
  esp_ota_img_states_t state;
  onTrial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
#endif
#if defined(BOODSKAP_HAS_DHT)
  dht.begin();
#endif
  BoardSetup setup = readBoardSetup(kept().c_str());
  if (setup.ok) use(setup);
  else {
    Serial.println("BOODSKAP waiting for its setup");
#if defined(BOODSKAP_HAS_BLE)
    bleStart();
#endif
  }
}

void loop() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n') {
      heard(incoming);
      incoming = "";
    } else if (c != '\r' && incoming.length() < LINE_MOST) {
      incoming += c;
    }
  }
#if defined(BOODSKAP_HAS_BLE)
  bleLoop();
#endif
#if defined(ESP32)
  if (onTrial && millis() > TRIAL_MS) {
    // Five minutes, and the Space accepted nothing from this program: back to the one before.
    Serial.println("BOODSKAP going back to the program before");
    esp_ota_mark_app_invalid_rollback_and_reboot();
    onTrial = false;  // only reached when the boot loader cannot go back
  }
#endif
  if (!thing || WiFi.status() != WL_CONNECTED) {
    delay(20);
    return;
  }
  if (!clockSet) {
    // The board needs the date to check the server's certificate.
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");
    clockSet = true;
  }
  thing->loop();
  if (lastSent != 0 && millis() - lastSent < 5000) {
    delay(20);
    return;
  }
#if defined(BOODSKAP_HAS_DHT)
  float temperature = dht.readTemperature();
  float humidity = dht.readHumidity();
  if (isnan(temperature) || isnan(humidity)) {
    // The sensor was not ready: ask it again in two seconds.
    lastSent = millis() - 3000;
    if (lastSent == 0) lastSent = 1;
    return;
  }
  thing->set("temperature_c", temperature, 1).set("humidity_percent", humidity, 0);
#else
  thing->set("wifi_dbm", (int)WiFi.RSSI()).set("running_seconds", millis() / 1000);
#endif
  // "firmware" is added by the library (setFirmware).
  bool arrived = thing->set("program_version", BOODSKAP_BOARD_VERSION).set("reboots", starts).send();
#if defined(ESP32)
  if (onTrial && arrived && thing->lastStatus() >= 200 && thing->lastStatus() < 300) {
    // The Space accepted a message from the new program: it stays.
    esp_ota_mark_app_valid_cancel_rollback();
    onTrial = false;
  }
#else
  (void)arrived;
#endif
  lastSent = millis();
  if (lastSent == 0) lastSent = 1;
  if (thing->overQuota()) {
    Serial.print("Limit reached: ");
    Serial.println(thing->limitReached());
  }
}
