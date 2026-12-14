// SPDX-License-Identifier: Apache-2.0
// The same over MQTT. Needs the PubSubClient library (Library Manager: "PubSubClient").
// The MQTT host, your Space's key and the Thing's name and token are on the Thing's page, under "Show the code".
#include <PubSubClient.h>
#include <Boodskap.h>

const char* WIFI_NAME     = "YOUR_WIFI_NAME";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

BoodskapMqtt thing("YOUR_MQTT_HOST", "YOUR_SPACE_KEY", "YOUR_THING_NAME", "YOUR_THING_TOKEN");

unsigned long lastSent = 0;

void setup() {
  Serial.begin(115200);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) delay(250);
  configTime(0, 0, "pool.ntp.org");
}

void loop() {
  thing.loop();  // keeps the connection alive
  if (millis() - lastSent >= 5000) {
    lastSent = millis();
    thing.send("wifi_dbm", (int)WiFi.RSSI());
    if (thing.overQuota()) Serial.println("Limit reached: " + thing.limitReached());
  }
}
