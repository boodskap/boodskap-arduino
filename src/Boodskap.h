// SPDX-License-Identifier: Apache-2.0
// Boodskap for Arduino (ESP32 and ESP8266).
//
//   #include <Boodskap.h>
//   Boodskap thing("YOUR_SPACE_ADDRESS", "YOUR_THING_TOKEN");
//   thing.send("temperature", 21.5);
//
// To do what your Space asks: thing.onCommand(yourFunction); and call thing.loop(); from loop().
//
// To take a new program your Space sends (signed by the Space's firmware key):
// thing.onUpdate("YOUR_UPDATE_KEY"); and thing.setFirmware("1.2.0"); says which program this one is.
//
// Connect to Wi-Fi first, the usual way. Over MQTT instead of HTTPS: see BoodskapMqtt below.
//
// Apache-2.0.
#pragma once
#include <Arduino.h>

#if defined(ESP32)
#include <HTTPClient.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#elif defined(ESP8266)
#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>
#include <Updater.h>
#include <WiFiClientSecure.h>
extern "C" {
#include "user_interface.h"
}
#else
#error "The Boodskap library supports ESP32 and ESP8266 boards."
#endif

// Checking an update's signature takes a moment: the board's other work gets its turn meanwhile.
#ifndef BOODSKAP_BREATHE
#define BOODSKAP_BREATHE() yield()
#endif

#include "BoodskapCore.h"
#include "BoodskapRootCA.h"

#ifndef BOODSKAP_UPDATE_PIECE
#define BOODSKAP_UPDATE_PIECE 1024  // bytes of a new program read and written at a time
#endif

// Trust: by default the board checks the server against Let's Encrypt's root certificate.
class BoodskapTls {
 public:
  // The board's own random numbers (from radio noise), for message keys.
  static unsigned long hardwareRandom() {
#if defined(ESP32)
    return esp_random();
#else
    return os_random();
#endif
  }

  // Use another root certificate (PEM text that stays in memory), for a server of your own.
  void setRootCertificate(const char* pem) {
    _pem = pem;
    _ready = false;
  }
  // Do not check who the server is. Only for trying things out on your own network.
  void setInsecure() {
    _pem = nullptr;
    _ready = false;
  }

 protected:
  WiFiClientSecure& secure() {
    if (!_ready) {
#if defined(ESP32)
      if (_pem) _tls.setCACert(_pem);
      else _tls.setInsecure();
#else
      if (_pem) {
        if (_anchors) delete _anchors;
        _anchors = new BearSSL::X509List(_pem);
        _tls.setTrustAnchors(_anchors);
      } else {
        _tls.setInsecure();
      }
#endif
      _ready = true;
    }
    return _tls;
  }

  // Fetch a new program as this Thing and write it beside the running one (ESP32: the other
  // partition; ESP8266: the free flash behind the program), handing every byte to `hash`. The last
  // piece is held back and not written: until keepProgram(true) the new program is not whole, so it
  // cannot be started, whatever happens. The server is checked as for every message.
  bool fetchProgram(const String& url, const String& auth, BoodskapSha256& hash, String& why) {
    dropProgram();
    if (WiFi.status() != WL_CONNECTED) {
      why = "The network is away.";
      return false;
    }
    WiFiClient plain;
    HTTPClient http;
    http.setTimeout(15000);
    if (!(url.startsWith("https://") ? http.begin(secure(), url) : http.begin(plain, url))) {
      why = "The network is away.";
      return false;
    }
    http.addHeader("Authorization", auth);
    int status = http.GET();
    int size = status == 200 ? http.getSize() : 0;
    if (status != 200 || size <= 0) {
      http.end();
      why = status == 200 ? String("The Space did not say how big the file is.") : String("The Space did not hand over the file (") + String(status) + ").";
      return false;
    }
    _piece = (uint8_t*)malloc(BOODSKAP_UPDATE_PIECE);
    if (!_piece || !Update.begin((size_t)size)) {
      http.end();
      why = _piece ? "The board has no room for the new program." : "The board has no memory left for an update.";
      dropProgram();
      return false;
    }
    _writing = true;
    auto* stream = http.getStreamPtr();
    size_t left = (size_t)size;
    unsigned long heard = millis();
    bool wrote = true;
    while (left > 0 && wrote) {
      size_t ready = stream ? (size_t)stream->available() : 0;
      if (ready == 0) {
        if (!http.connected() || millis() - heard > 15000) break;  // it stopped coming
        delay(1);
        continue;
      }
      // More came, so what is held is not the last piece: it can be written.
      if (_held > 0) wrote = Update.write(_piece, _held) == _held;
      _held = 0;
      if (!wrote) break;
      size_t want = ready < left ? ready : left;
      if (want > BOODSKAP_UPDATE_PIECE) want = BOODSKAP_UPDATE_PIECE;
      size_t got = stream->readBytes(_piece, want);
      hash.update(_piece, got);
      _held = got;
      left -= got;
      if (got > 0) heard = millis();
    }
    http.end();
    if (left > 0) {
      why = wrote ? "The file did not arrive whole." : "The new program could not be written.";
      dropProgram();
      return false;
    }
    return true;
  }
  // Start again, into the new program.
  static void restartBoard(BoodskapCore*) {
    delay(200);
    ESP.restart();
  }
  // good: write the piece that was held back and make the new program the one to start. Not good:
  // abandon what was written. True: the new program starts next.
  bool keepProgram(bool good) {
    bool kept = good && _writing && _held > 0 && Update.write(_piece, _held) == _held && Update.end();
    if (kept) _writing = false;
    dropProgram();
    return kept;
  }

 private:
  void dropProgram() {
    if (_writing) {
#if defined(ESP32)
      Update.abort();
#else
      Update.end();  // not whole: this only lets go of it
#endif
    }
    _writing = false;
    _held = 0;
    if (_piece) free(_piece);
    _piece = nullptr;
  }

  uint8_t* _piece = nullptr;
  size_t _held = 0;
  bool _writing = false;
  WiFiClientSecure _tls;
  const char* _pem = BOODSKAP_ROOT_CA;
  bool _ready = false;
#if defined(ESP8266)
  BearSSL::X509List* _anchors = nullptr;
#endif
};

// A Space's key: the last part of its address.
inline String boodskapSpaceOf(const String& address) {
  String space = address;
  while (space.endsWith("/")) space.remove(space.length() - 1);
  int slash = -1;
  for (int at = space.indexOf('/'); at >= 0; at = space.indexOf('/', (unsigned int)at + 1)) slash = at;
  return space.substring((unsigned int)(slash + 1), space.length());
}

// Sends over HTTPS, and asks for commands. Make it from the Space address and the Thing's token.
class Boodskap : public BoodskapCore, public BoodskapTls {
 public:
  Boodskap(const char* spaceAddress, const char* thingToken) : _url(spaceAddress), _auth(String("Bearer ") + thingToken) {
    while (_url.endsWith("/")) _url.remove(_url.length() - 1);
    _address = _url;
    _commands = _url + "/commands";
    _url += "/messages";
  }

  // Take a new program when the Space sends one: the command "update" is then handled here and not
  // by your function. publicKeyBase64: the Space's update key (44 signs), from its Firmware screen.
  // Only a program signed with that Space's key, for that Space, is fetched, written and started.
  // Call thing.loop() from loop(). onUpdateProblem(yourFunction) hears why one was not taken.
  void onUpdate(const char* publicKeyBase64) { listenForUpdates(publicKeyBase64, boodskapSpaceOf(_address), &Boodskap::fetchUpdate, &Boodskap::keepUpdate, &BoodskapTls::restartBoard); }
  // The same, with the key as its 32 bytes.
  void onUpdate(const uint8_t publicKey[32]) { listenForUpdates(publicKey, boodskapSpaceOf(_address), &Boodskap::fetchUpdate, &Boodskap::keepUpdate, &BoodskapTls::restartBoard); }

 protected:
  static bool fetchUpdate(BoodskapCore* self, const BoodskapUpdate& update, BoodskapSha256& hash, String& why) {
    Boodskap* thing = static_cast<Boodskap*>(self);
    return thing->fetchProgram(thing->_address + "/firmware/" + update.id + "/content", thing->_auth, hash, why);
  }
  static bool keepUpdate(BoodskapCore* self, bool good) { return static_cast<Boodskap*>(self)->keepProgram(good); }
  int askCommands(const String& after, String& answer) override {
    String url = _commands;
    if (after.length() > 0) url += "?after=" + after;
    HTTPClient http;
    if (!begin(http, url)) return 0;
    int status = http.GET();
    if (status >= 200 && status < 300) answer = http.getString();
    http.end();
    return status;
  }
  int answerCommand(const String& id) override {
    HTTPClient http;
    if (!begin(http, _commands + "/" + id + "/ack")) return 0;
    http.addHeader("Content-Type", "application/json");
    int status = http.POST("{}");
    http.end();
    return status;
  }
  int post(const String& key, const String& body, String& answer) override {
    HTTPClient http;
    if (!begin(http, _url)) return 0;
    http.addHeader("Content-Type", body.startsWith("{") ? "application/json" : "text/plain");
    http.addHeader("Idempotency-Key", key);
    int status = http.POST(body);
    // Only a refusal is read: it says why. An accepted message needs no reading, which saves memory.
    if (status >= 400) answer = http.getString();
    http.end();
    return status;
  }
  unsigned long random32() override { return hardwareRandom(); }

 private:
  // Start a request as this Thing. False: there is no network now.
  bool begin(HTTPClient& http, const String& url) {
    if (WiFi.status() != WL_CONNECTED) return false;
    http.setTimeout(10000);
    bool begun = url.startsWith("https://") ? http.begin(secure(), url) : http.begin(_plain, url);
    if (begun) http.addHeader("Authorization", _auth);
    return begun;
  }

  String _url;
  String _address;
  String _commands;
  String _auth;
  WiFiClient _plain;
};

// Sends over MQTT. Needs the PubSubClient library (Library Manager: "PubSubClient" by Nick O'Leary).
#if __has_include(<PubSubClient.h>)
#include <PubSubClient.h>

class BoodskapMqtt : public BoodskapCore, public BoodskapTls {
 public:
  // mqttHost: where Things connect over MQTT, from your Thing's page. space: your Space's key.
  // thing: the name this Thing sends under. thingToken: its token.
  BoodskapMqtt(const char* mqttHost, const char* space, const char* thing, const char* thingToken, uint16_t port = 8883)
      : _host(mqttHost), _user(String(space) + "/" + thing), _token(thingToken), _topic(String("spaces/") + space + "/things/" + thing), _port(port), _mqtt(_plain) {}

  // Keep the connection alive, do the commands that came and deliver what waits. Call it from loop().
  // With onCommand(yourFunction) the connection is held open, so a command arrives the moment it is sent.
  bool loop() {
    if (_mqtt.connected()) {
      hear();
      _mqtt.loop();
    }
    return BoodskapCore::loop();
  }

  // Take a new program when the Space sends one (see Boodskap::onUpdate). The command comes over
  // MQTT; the file is fetched over HTTPS, so this also needs the Space address, from your Thing's page.
  void onUpdate(const char* publicKeyBase64, const char* spaceAddress) {
    _address = spaceAddress;
    while (_address.endsWith("/")) _address.remove(_address.length() - 1);
    listenForUpdates(publicKeyBase64, _user.substring(0, (unsigned int)_user.indexOf('/')), &BoodskapMqtt::fetchUpdate, &BoodskapMqtt::keepUpdate, &BoodskapTls::restartBoard);
  }

 protected:
  static bool fetchUpdate(BoodskapCore* self, const BoodskapUpdate& update, BoodskapSha256& hash, String& why) {
    BoodskapMqtt* thing = static_cast<BoodskapMqtt*>(self);
    // One checked connection at a time: a board's memory does not hold two. The MQTT one is let go
    // for the fetch and comes back by itself.
    thing->_mqtt.disconnect();
    return thing->fetchProgram(thing->_address + "/firmware/" + update.id + "/content", String("Bearer ") + thing->_token, hash, why);
  }
  static bool keepUpdate(BoodskapCore* self, bool good) { return static_cast<BoodskapMqtt*>(self)->keepProgram(good); }
  int post(const String& key, const String& body, String& answer) override {
    (void)key;
    if (WiFi.status() != WL_CONNECTED) return 0;
    if (!_mqtt.connected() && !open()) return 0;
    // The broker says nothing when it takes a message. A refusal comes on the errors topic, a moment later.
    if (_refused.length() > 0) {
      answer = _refused;
      _refused = "";
      return 429;
    }
    return _mqtt.publish((_topic + "/messages").c_str(), body.c_str()) ? 202 : 0;
  }
  unsigned long random32() override { return hardwareRandom(); }
  // Nothing is asked over MQTT: commands come by themselves. This only brings the connection back.
  int askCommands(const String& after, String& answer) override {
    (void)after;
    if (WiFi.status() != WL_CONNECTED) return 0;
    if (!_mqtt.connected() && !open()) return 0;
    hear();
    answer = "{\"data\":[]}";
    return 200;
  }
  int answerCommand(const String& id) override {
    if (WiFi.status() != WL_CONNECTED) return 0;
    if (!_mqtt.connected() && !open()) return 0;
    return _mqtt.publish((_topic + "/acks").c_str(), (String("{\"command\":\"") + id + "\"}").c_str()) ? 200 : 0;
  }

 private:
  // Ask for this Thing's commands once a function waits for them: before that, nobody would do them.
  void hear() {
    if (_hearing || !listening()) return;
    _hearing = _mqtt.subscribe((_topic + "/commands").c_str(), 1);
  }
  bool open() {
    if (_port == 1883) _mqtt.setClient(_plain);
    else _mqtt.setClient(secure());
    _mqtt.setServer(_host.c_str(), _port);
    _mqtt.setBufferSize(1024);
    _mqtt.setCallback([this](char* topic, uint8_t* payload, unsigned int length) {
      // Copied first: the buffer it came in is used again when your function sends something.
      String text;
      text.reserve(length);
      for (unsigned int i = 0; i < length; i++) text += (char)payload[i];
      if (String(topic).endsWith("/commands")) {
        arrived(text);
        return;
      }
      // Only a plan limit matters here: it stops the sending until the limit is raised.
      if (BoodskapCore::textOf(text, "meter").length() > 0) _refused = text;
    });
    String id = _user;
    id.replace("/", "-");
    if (!_mqtt.connect(id.c_str(), _user.c_str(), _token.c_str())) return false;
    _mqtt.subscribe((_topic + "/errors").c_str());
    _hearing = false;
    hear();
    return true;
  }

  String _host;
  String _user;
  String _token;
  String _topic;
  String _refused;
  String _address;
  bool _hearing = false;
  uint16_t _port;
  WiFiClient _plain;
  PubSubClient _mqtt;
};
#endif
