# Boodskap for Arduino

Send values from an ESP32 or ESP8266 to your Space, over HTTPS or MQTT.

Arduino app: Library Manager, search "Boodskap". PlatformIO: `lib_deps = Boodskap`.

```cpp
#include <Boodskap.h>

Boodskap thing("YOUR_SPACE_ADDRESS", "YOUR_THING_TOKEN");
// in loop(), once Wi-Fi is connected:
thing.send("temperature", 21.5);
```

Both values are on your Thing's page, under "Show the code". A whole sketch is in
`examples/SendTemperature`. Several values in one message:
`thing.set("temperature", 21.5).set("door", true).send();`

## What `send` does for you

- **Keeps a small queue.** If Wi-Fi is away, up to 8 messages wait and go out, in order, when it is back.
  Call `thing.loop()` from `loop()` to deliver them without sending something new. `thing.pending()` says
  how many wait.
- **Backs off.** After a failure it waits before the next try, twice as long each time, up to a minute.
- **Stops at a limit.** When your plan's limit is reached it stops knocking. `thing.overQuota()` is true and
  `thing.limitReached()` names the limit.
- **Checks the server.** It trusts Let's Encrypt's root certificate, so the board needs the date
  (`configTime`, as in the example). `thing.setRootCertificate(pem)` uses another one.

## Doing what your Space asks

A button, switch or slider on a Board sends your Thing a command: a name, and sometimes a value.

```cpp
void doIt(const char* name, const char* value) {
  if (strcmp(name, "pump") == 0) digitalWrite(PUMP_PIN, strcmp(value, "true") == 0 ? HIGH : LOW);
}
// in setup():
thing.onCommand(doIt);
// in loop(), every time round:
thing.loop();
```

The value comes as text: `"true"` or `"false"` for a switch, a number such as `"40"` for a slider
(`atof(value)` makes it a number), and `""` for a plain press. When your function returns, the Space is told
it was done, and the Board says "Done". A function that returns `bool` can say it was not done by returning
`false`. A command sent while your Thing was away arrives when it is back, for an hour. `thing.loop()` asks
every two seconds, however often it runs; `thing.onCommand(doIt, 500)` asks every half second. Keep
`delay()` in your `loop()` short, because nothing is asked while it waits. It needs the Thing's own token.

With `BoodskapMqtt` the connection is held open, so a command arrives the moment it is sent:
`thing.onCommand(doIt)` and `thing.loop()` are the same, nothing is asked, and the connection comes back
by itself when it was lost.

## Taking a new program from your Space

Your Space can send a new program to boards that already run (its Firmware screen). A board takes it
only when it is signed by your Space's firmware key, so give the board that Space's update key:

```cpp
// in setup():
thing.setFirmware("1.2.0");          // which program this one is
thing.onUpdate("YOUR_UPDATE_KEY");   // take the programs this Space signed
// in loop(), every time round:
thing.loop();
```

The update arrives as the command `update`; with `onUpdate` the library handles it and your `onCommand`
function does not get it. In this order: it checks the signature (Ed25519, by your Space's key, over the
Space, the version and the file's SHA-256) before it fetches anything; fetches the file over HTTPS as
this Thing, checking the server as for every message; writes it beside the running program while
working out its SHA-256; and only when that is the signed one makes it the program to start, tells the
Space "done" and restarts. A file signed by another Space's key, or for another Space, is never fetched.
A file that is not the signed one is never whole on the board: its last piece is held back until the
SHA-256 was seen. `thing.onUpdateProblem(yourFunction)` hears why an update was not taken
(`void yourFunction(const char* why)`); the Space is then not told "done". A board with no key, or one
that cannot be read, refuses every update.

`setFirmware` adds the Signal `firmware` to every message made with `set` or `send(name, value)` (not
to one you built yourself with `sendJson`), so the Space sees which program a board runs and when a
new one took over. How often a board has started is yours to count and send, as `reboots`: the library
keeps nothing on the board. The program in `firmware/BoodskapBoard` does both.

With `BoodskapMqtt` the command comes over MQTT and the file over HTTPS, so it also needs the Space
address: `thing.onUpdate("YOUR_UPDATE_KEY", "YOUR_SPACE_ADDRESS");`. The MQTT connection is let go
while the file is fetched and comes back by itself.

What to know:

- **Checking the signature takes a moment.** It is arithmetic written out in the library, with no
  hardware help: an estimate, not a measurement, is under a second on an ESP32 and a few seconds on
  an ESP8266. It needs about 3 KB of memory for that moment. A sketch that never calls `onUpdate`
  carries none of it.
- **ESP32: two programs, and a way back.** The new program goes to the other partition, so the layout
  of the board's memory must have two (the default one has). To have a new program put back when it
  does not work, do what `firmware/BoodskapBoard` does: define `verifyRollbackLater()` returning
  `true`, call `esp_ota_mark_app_valid_cancel_rollback()` once the Space accepted a message
  (`thing.send(...)` returned true and `thing.lastStatus()` is 2xx), and
  `esp_ota_mark_app_invalid_rollback_and_reboot()` when 5 minutes went by without one. It is the boot
  loader that goes back, and only one built with rollback enabled does: whether yours is depends on
  how it was built (the one that comes with the ESP32 Arduino core 3.3 is; check yours). Without it
  the new program simply stays.
- **ESP8266: one program, no way back.** The new program is written into the free flash behind the
  running one and copied over it at the restart (the core's `Updater`), so the board needs that much
  free flash, and a new program that does not work stays until it is written again over the cable.
- The library does not hold your version back: a Space may send an older program on purpose
  ("Put the old one back").

## MQTT

Install the PubSubClient library, then use `BoodskapMqtt thing("YOUR_MQTT_HOST", "YOUR_SPACE_KEY",
"YOUR_THING_NAME", "YOUR_THING_TOKEN");` with the same `send`. See `examples/SendOverMqtt`.

Apache-2.0.
