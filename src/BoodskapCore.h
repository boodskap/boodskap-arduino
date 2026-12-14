// SPDX-License-Identifier: Apache-2.0
// Boodskap for Arduino: the part that does not care how bytes travel. A small queue, back-off, the
// meaning of the API's answers, the commands a Space sends, and the order in which a new program is
// taken (BoodskapUpdate.h). It uses nothing but Arduino's String and millis(), so it is tested on a
// computer as it is (test/host).
//
// Apache-2.0.
#pragma once
#include <Arduino.h>

#include "BoodskapUpdate.h"

#ifndef BOODSKAP_QUEUE_SIZE
#define BOODSKAP_QUEUE_SIZE 8  // messages kept while the network is away; each is one String
#endif

#ifndef BOODSKAP_COMMANDS_REMEMBERED
#define BOODSKAP_COMMANDS_REMEMBERED 8  // commands already done that are remembered, so none is done twice
#endif

// Your function for commands. name: what to do. value: "true" or "false", a number as text, the text
// itself, or "" for a plain press. Return nothing, or return false to say "this was not done".
typedef void (*BoodskapCommandHandler)(const char* name, const char* value);
typedef bool (*BoodskapCommandCheck)(const char* name, const char* value);
// Your function for an update that was not taken. why: one sentence.
typedef void (*BoodskapUpdateProblem)(const char* why);

class BoodskapCore {
 public:
  virtual ~BoodskapCore() {}

  // Add a value to the message being put together: thing.set("temperature", 21.5).set("door", true).send();
  BoodskapCore& set(const char* name, double value, int decimals = 2) { return field(name, isfinite(value) ? String(value, decimals) : String("null")); }
  BoodskapCore& set(const char* name, float value, int decimals = 2) { return set(name, (double)value, decimals); }
  BoodskapCore& set(const char* name, int value) { return field(name, String(value)); }
  BoodskapCore& set(const char* name, long value) { return field(name, String(value)); }
  BoodskapCore& set(const char* name, unsigned long value) { return field(name, String(value)); }
  BoodskapCore& set(const char* name, bool value) { return field(name, value ? "true" : "false"); }
  BoodskapCore& set(const char* name, const char* text) { return field(name, quoted(text)); }
  BoodskapCore& set(const char* name, const String& text) { return field(name, quoted(text.c_str())); }

  // Send what was set. True: it arrived and nothing waits any more.
  bool send() {
    if (_building.length() == 0) return deliver();
    if (_firmware.length() > 0) field("firmware", quoted(_firmware.c_str()));
    String message = "{" + _building + "}";
    _building = "";
    return sendJson(message);
  }
  // One value, in one call: thing.send("temperature", 21.5);
  template <typename T>
  bool send(const char* name, T value) {
    set(name, value);
    return send();
  }
  // A message you built yourself: JSON, CSV or key=value text.
  bool sendJson(const String& message) {
    if (_count == BOODSKAP_QUEUE_SIZE) drop();  // full: the oldest goes, the newest readings matter most
    Item& item = _queue[(_first + _count) % BOODSKAP_QUEUE_SIZE];
    item.body = message;
    // The same key on every try of this message, so it is never counted twice. It must not come back
    // after a restart, or a new message would be taken for an old one: so it is random, not a counter.
    item.key = String(random32(), HEX) + "-" + String(random32(), HEX) + "-" + String(++_sent, HEX);
    _count++;
    return deliver();
  }

  // Do what the Space asks: your function is called from loop() for each command, in order. When it
  // returns, the Space is told it was done. everyMs: how often to ask. onCommand(nullptr) stops listening.
  void onCommand(BoodskapCommandHandler handler, unsigned long everyMs = 2000) { listen(handler, nullptr, everyMs); }
  // The same with a function that returns false when it could not do it: the Space is then not told "done".
  void onCommand(BoodskapCommandCheck handler, unsigned long everyMs = 2000) { listen(nullptr, handler, everyMs); }
  void onCommand(decltype(nullptr)) { listen(nullptr, nullptr, 2000); }
  // The HTTP status of the last time it asked for commands. 200: fine. 401, 403 or 404: the token or the
  // Space address is wrong, and it stopped asking. 0 or less: the network was away.
  int commandStatus() const { return _commandStatus; }

  // Which program this is, for example "1.2.0" (1 to 24 letters, digits, dots, underscores, dashes).
  // It goes out as the Signal "firmware" with every message made with set() or send(name, value), so
  // the Space sees which program a board runs, and when a new one took over.
  void setFirmware(const char* version) { _firmware = boodskapVersionOk(version) ? version : ""; }
  // Hear why an update was not taken: yourFunction(why). The Space is not told "done" for it.
  void onUpdateProblem(BoodskapUpdateProblem heard) { _updateProblem = heard; }

  // Call it from loop(): it asks for commands and does them, takes an update that came, and delivers
  // the messages that wait.
  bool loop() {
    commands();
    update();
    return deliver();
  }

  // Try to deliver what waits. True: nothing waits any more.
  bool deliver() {
    while (_count > 0) {
      unsigned long now = millis();
      if (_wait > 0 && now - _lastTry < _wait) return false;  // too soon after a failure
      Item& item = _queue[_first];
      String answer;
      _lastTry = now;
      _status = post(item.key, item.body, answer);
      if (_status >= 200 && _status < 300) {
        drop();
        _wait = 0;
        _overQuota = false;
        continue;
      }
      String meter = textOf(answer, "meter");
      if (_status == 429 && meter.length() > 0 && meter != "apiRequestsPerMinute") {
        // A plan limit: nothing that waits would get in either. Drop it all, say which limit, and do not
        // knock again for a while.
        _overQuota = true;
        _meter = meter;
        _count = 0;
        _wait = _maxWait;
        return false;
      }
      if (_status <= 0 || _status == 408 || _status == 429 || _status >= 500) {
        _wait = _wait == 0 ? _firstWait : (_wait * 2 > _maxWait ? _maxWait : _wait * 2);  // worth trying later
        return false;
      }
      drop();  // the API will never take this one (a wrong token, a message it cannot read)
      _wait = 0;
    }
    return true;
  }

  int pending() const { return _count; }
  // The HTTP status of the last try. 202: accepted. 0 or less: the network was away.
  int lastStatus() const { return _status; }
  // True after the API said a limit of the plan is reached. limitReached() names it, for example messagesPerMonth.
  bool overQuota() const { return _overQuota; }
  const String& limitReached() const { return _meter; }
  // First wait after a failure and the longest one, in milliseconds. Defaults: 1 second, 1 minute.
  void setRetry(unsigned long firstMs, unsigned long maxMs) {
    _firstWait = firstMs;
    _maxWait = maxMs;
  }

  // The value of "name":"..." in a JSON answer, or "" when it is not there. Small on purpose.
  static String textOf(const String& json, const char* name) {
    String needle = String("\"") + name + "\":\"";
    int at = json.indexOf(needle);
    if (at < 0) return "";
    int from = at + needle.length();
    int to = json.indexOf('"', from);
    return to < 0 ? String("") : json.substring(from, to);
  }

  // Reads the API's answer to "which commands wait?": {"data":[{"id":"...","name":"...","value":...},...]}.
  // Calls `each(id, name, value, self)` for every command, in order. Returns false when the text is not that.
  // There is no JSON library on a board, so it is read by hand: every string, also the ones it skips, is
  // read to its real end, so a quote or a bracket inside a value cannot confuse it.
  static bool readCommands(const char* json, void (*each)(const String& id, const String& name, const String& value, void* self), void* self) {
    const char* at = json;
    if (!jsonIs(at, '{')) return false;
    if (jsonIs(at, '}')) return true;
    do {
      String key;
      if (!jsonText(at, &key) || !jsonIs(at, ':')) return false;
      if (key != "data") {
        if (!jsonSkip(at)) return false;
        continue;
      }
      if (!jsonIs(at, '[')) return false;
      if (jsonIs(at, ']')) continue;
      do {
        String id, name, value;
        if (!jsonIs(at, '{')) return false;
        if (!jsonIs(at, '}')) {
          do {
            String field;
            if (!jsonText(at, &field) || !jsonIs(at, ':')) return false;
            jsonSpace(at);
            bool ok = field == "id" ? jsonText(at, &id) : field == "name" ? jsonText(at, &name) : field == "value" ? jsonScalar(at, value) : jsonSkip(at);
            if (!ok) return false;
          } while (jsonIs(at, ','));
          if (!jsonIs(at, '}')) return false;
        }
        if (id.length() > 0) each(id, name, value, self);
      } while (jsonIs(at, ','));
      if (!jsonIs(at, ']')) return false;
    } while (jsonIs(at, ','));
    return jsonIs(at, '}');
  }

 protected:
  // Is a function of yours waiting for commands, or the board for an update?
  bool listening() const { return !_commandsOff && (_handler || _check || _updateOn); }

  // ---------- Updates: a new program, sent as the command "update" ----------
  // How a board fetches, keeps and starts a new program. These are handed over as functions, and
  // not built into every Thing, so a sketch that never calls onUpdate carries none of it.
  //   fetch: get the update's file as this Thing and write it beside the running program, handing
  //     every byte to `hash` on the way. It must not become the program to start yet. False: it did
  //     not work, and `why` says so in a sentence.
  //   keep(true): the file is the one that was signed, so make it the program to start; true when
  //     it will start next. keep(false): abandon what was written.
  //   restart: start again, into the new program.
  typedef bool (*UpdateFetch)(BoodskapCore* self, const BoodskapUpdate& update, BoodskapSha256& hash, String& why);
  typedef bool (*UpdateKeep)(BoodskapCore* self, bool good);
  typedef void (*UpdateRestart)(BoodskapCore* self);
  // Take updates signed by the Space's firmware key. `spaceKey`: the Space this Thing is in. Without a
  // key that can be read every update is refused: a board never takes a program nobody signed for it.
  void listenForUpdates(const uint8_t* publicKey, const String& spaceKey, UpdateFetch fetch, UpdateKeep keep, UpdateRestart restart) {
    _updateOn = true;
    _updateKeyed = publicKey != nullptr;
    if (publicKey) memcpy(_updateKey, publicKey, 32);
    _updateSpace = spaceKey;
    _updateFetch = fetch;
    _updateKeep = keep;
    _updateRestart = restart;
    _updateTake = &BoodskapCore::takeUpdate;
    _commandsOff = false;
  }
  void listenForUpdates(const char* publicKeyBase64, const String& spaceKey, UpdateFetch fetch, UpdateKeep keep, UpdateRestart restart) {
    uint8_t key[32];
    listenForUpdates(boodskapUpdateKey(publicKeyBase64, key) ? key : (const uint8_t*)nullptr, spaceKey, fetch, keep, restart);
  }

  // A command that came by itself, over a connection that is held: {"id":"...","name":"...","value":...}.
  // It is done once and answered like one that was asked for. False when the text is not a command.
  bool arrived(const String& command) { return readCommands((String("{\"data\":[") + command + "]}").c_str(), &BoodskapCore::one, this); }

  // Ask which commands wait for this Thing. `after`: the last one it handled, or "". The answer's text goes
  // into `answer`. Returns the HTTP status. A way of sending that cannot ask says 404: it is not asked again.
  virtual int askCommands(const String& after, String& answer) {
    (void)after;
    (void)answer;
    return 404;
  }
  // Tell the Space that a command was done. Returns the HTTP status.
  virtual int answerCommand(const String& id) {
    (void)id;
    return 404;
  }
  // One try: deliver `body`. Returns the HTTP status (202 when accepted), or 0 or less when the network is away.
  virtual int post(const String& key, const String& body, String& answer) = 0;
  // 32 bits nobody could guess, different after every restart. Boards have a hardware source for it.
  virtual unsigned long random32() = 0;

 private:
  struct Item {
    String key;
    String body;
  };
  BoodskapCore& field(const char* name, const String& json) {
    if (_building.length() > 0) _building += ",";
    _building += quoted(name) + ":" + json;
    return *this;
  }
  static String quoted(const char* text) {
    String out = "\"";
    for (const char* c = text; *c; c++) {
      if (*c == '"' || *c == '\\') out += '\\';
      if ((unsigned char)*c < 0x20) out += ' ';
      else out += *c;
    }
    return out + "\"";
  }

  // ---------- Commands: asked for, done in order, answered ----------
  void listen(BoodskapCommandHandler plain, BoodskapCommandCheck checked, unsigned long everyMs) {
    _handler = plain;
    _check = checked;
    _every = everyMs < 100 ? 100 : everyMs;
    _commandWait = 0;
    _commandsOff = false;
  }
  void commands() {
    // _busy: your function may call loop() itself; that must not start a second round inside the first.
    if (_busy || _commandsOff || (!_handler && !_check && !_updateOn)) return;
    unsigned long now = millis();
    if (_commandWait > 0 && now - _lastAsked < _commandWait) return;
    _lastAsked = now;
    _busy = true;
    answerWaiting();
    String answer;
    _commandStatus = askCommands(_lastCommand, answer);
    if (_commandStatus == 401 || _commandStatus == 403 || _commandStatus == 404) {
      _commandsOff = true;  // a wrong token, no such Space: this will never work, so stop asking
    } else if (_commandStatus >= 200 && _commandStatus < 300 && readCommands(answer.c_str(), &BoodskapCore::one, this)) {
      _commandWait = _every;
    } else {
      // The network is away: ask again, less often, until it is back.
      unsigned long wait = _commandWait > 0 ? _commandWait : _every;
      unsigned long longer = (wait > _firstWait ? wait : _firstWait) * 2;
      _commandWait = longer > _maxWait ? _maxWait : longer;
    }
    _busy = false;
  }
  static void one(const String& id, const String& name, const String& value, void* self) { ((BoodskapCore*)self)->handle(id, name, value); }
  void handle(const String& id, const String& name, const String& value) {
    _lastCommand = id;
    // The API hands a command out again when it did not hear the answer: it is not done twice.
    for (int i = 0; i < BOODSKAP_COMMANDS_REMEMBERED; i++) {
      if (_handled[i] == id) return;
    }
    _handled[_nextHandled] = id;
    _nextHandled = (_nextHandled + 1) % BOODSKAP_COMMANDS_REMEMBERED;
    if (_updateOn && name == "update") {
      // Not for your function. It is taken in loop(), once the commands have been read: fetching a
      // program needs the connection the commands came over.
      _updateId = id;
      _updateValue = value;
      return;
    }
    if (_check) {
      if (!_check(name.c_str(), value.c_str())) return;  // not done: the Space is not told
    } else if (_handler) {
      _handler(name.c_str(), value.c_str());
    } else {
      return;  // your function stopped the listening while this answer was read
    }
    if (!answered(answerCommand(id))) {
      // The Space did not hear it: it is told again before the next asking. When too many wait, the oldest goes.
      _unanswered[_nextUnanswered] = id;
      _nextUnanswered = (_nextUnanswered + 1) % BOODSKAP_COMMANDS_REMEMBERED;
    }
  }
  void answerWaiting() {
    for (int i = 0; i < BOODSKAP_COMMANDS_REMEMBERED; i++) {
      if (_unanswered[i].length() > 0 && answered(answerCommand(_unanswered[i]))) _unanswered[i] = "";
    }
  }
  void update() {
    if (_updateId.length() > 0 && _updateTake) _updateTake(this);
  }
  // The order matters: nothing is fetched before the signature was checked, and nothing is started
  // before the file was seen to be the one that was signed.
  static void takeUpdate(BoodskapCore* self) {
    String id = self->_updateId;
    BoodskapUpdate next = readUpdate(self->_updateValue.c_str());
    self->_updateId = "";
    self->_updateValue = "";
    if (!next.ok) return self->refused("The update could not be read.");
    if (!self->_updateKeyed) return self->refused("This board has no update key, so it takes no update.");
    if (!updateSigned(next, self->_updateSpace.c_str(), self->_updateKey)) return self->refused("The update is not signed by this Space's key.");
    BoodskapSha256 hash;
    String why;
    if (!self->_updateFetch(self, next, hash, why)) {
      self->_updateKeep(self, false);
      return self->refused(why.c_str());
    }
    uint8_t sum[32];
    hash.finish(sum);
    if (boodskapHex(sum, 32) != next.sha256) {
      self->_updateKeep(self, false);
      return self->refused("The file is not the one that was signed.");
    }
    if (!self->_updateKeep(self, true)) return self->refused("The new program could not be kept on the board.");
    // The Space is told it was done (three tries: after the restart nobody remembers), and what waits goes out.
    for (int i = 0; i < 3 && !answered(self->answerCommand(id)); i++) {}
    self->deliver();
    self->_updateRestart(self);
  }
  void refused(const char* why) {
    if (_updateProblem) _updateProblem(why);
  }

  // Heard, gone (404) or too late (409): nothing more to say. Anything else: say it again later.
  static bool answered(int status) { return (status >= 200 && status < 300) || status == 404 || status == 409; }

  // The small JSON reader behind readCommands. `at` moves forward over what was read.
  static void jsonSpace(const char*& at) {
    while (*at == ' ' || *at == '\n' || *at == '\r' || *at == '\t') at++;
  }
  static bool jsonIs(const char*& at, char c) {
    jsonSpace(at);
    if (*at != c) return false;
    at++;
    return true;
  }
  // A string, with its escapes undone. `into` may be null: then it is only stepped over.
  static bool jsonText(const char*& at, String* into) {
    jsonSpace(at);
    if (*at != '"') return false;
    for (at++; *at && *at != '"'; at++) {
      char c = *at;
      if (c == '\\') {
        c = *++at;
        if (c == 0) return false;
        if (c == 'n') c = '\n';
        else if (c == 't') c = '\t';
        else if (c == 'r') c = '\r';
        else if (c == 'b' || c == 'f') c = ' ';
        else if (c == 'u') {
          // Four hex digits. Plain letters and signs are kept; anything else becomes "?".
          unsigned code = 0;
          for (int i = 0; i < 4; i++) {
            char h = *++at;
            if (h >= '0' && h <= '9') code = code * 16 + (unsigned)(h - '0');
            else if ((h | 0x20) >= 'a' && (h | 0x20) <= 'f') code = code * 16 + (unsigned)((h | 0x20) - 'a' + 10);
            else return false;
          }
          c = code >= 0x20 && code < 0x7f ? (char)code : (code == 9 || code == 10 || code == 13) ? (char)code : '?';
        }
      }
      if (into) *into += c;
    }
    if (*at != '"') return false;
    at++;
    return true;
  }
  // A command's value as text: a string as it is, true, false or a number as written, and "" for null.
  static bool jsonScalar(const char*& at, String& into) {
    jsonSpace(at);
    if (*at == '"') return jsonText(at, &into);
    if (*at == '{' || *at == '[') return jsonSkip(at);
    const char* from = at;
    while (*at && *at != ',' && *at != '}' && *at != ']' && *at != ' ' && *at != '\n' && *at != '\r' && *at != '\t') at++;
    if (at == from) return false;
    for (const char* c = from; c < at; c++) into += *c;
    if (into == "null") into = "";
    return true;
  }
  // Step over any value: a string, a number, true, false, null, or a whole list or object.
  static bool jsonSkip(const char*& at) {
    jsonSpace(at);
    if (*at == '"') return jsonText(at, nullptr);
    if (*at != '{' && *at != '[') {
      const char* from = at;
      while (*at && *at != ',' && *at != '}' && *at != ']') at++;
      return at != from;
    }
    int depth = 0;
    do {
      if (*at == '"') {
        if (!jsonText(at, nullptr)) return false;
        continue;
      }
      if (*at == '{' || *at == '[') depth++;
      else if (*at == '}' || *at == ']') depth--;
      else if (*at == 0) return false;
      at++;
    } while (depth > 0);
    return true;
  }

  void drop() {
    _queue[_first].body = "";
    _queue[_first].key = "";
    _first = (_first + 1) % BOODSKAP_QUEUE_SIZE;
    _count--;
  }

  Item _queue[BOODSKAP_QUEUE_SIZE];
  int _first = 0;
  int _count = 0;
  String _building;
  String _meter;
  bool _overQuota = false;
  int _status = 0;
  unsigned long _sent = 0;
  unsigned long _wait = 0;
  unsigned long _lastTry = 0;
  unsigned long _firstWait = 1000;
  unsigned long _maxWait = 60000;

  BoodskapCommandHandler _handler = nullptr;
  BoodskapCommandCheck _check = nullptr;
  String _lastCommand;
  String _handled[BOODSKAP_COMMANDS_REMEMBERED];
  String _unanswered[BOODSKAP_COMMANDS_REMEMBERED];
  int _nextHandled = 0;
  int _nextUnanswered = 0;
  int _commandStatus = 0;
  bool _commandsOff = false;
  bool _busy = false;
  unsigned long _every = 2000;
  unsigned long _commandWait = 0;
  unsigned long _lastAsked = 0;

  bool _updateOn = false;
  bool _updateKeyed = false;
  uint8_t _updateKey[32] = {0};
  String _updateSpace;
  String _updateId;
  String _updateValue;
  String _firmware;
  BoodskapUpdateProblem _updateProblem = nullptr;
  UpdateFetch _updateFetch = nullptr;
  UpdateKeep _updateKeep = nullptr;
  UpdateRestart _updateRestart = nullptr;
  void (*_updateTake)(BoodskapCore* self) = nullptr;
};
