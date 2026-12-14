// SPDX-License-Identifier: Apache-2.0
// Sends a value every 5 seconds. Fill in the four lines below and upload.
// Your Space address and the Thing's token are on the Thing's page, under "Show the code".
#include <Boodskap.h>

const char* WIFI_NAME     = "YOUR_WIFI_NAME";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

Boodskap thing("YOUR_SPACE_ADDRESS", "YOUR_THING_TOKEN");

void setup() {
  Serial.begin(115200);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) delay(250);
  configTime(0, 0, "pool.ntp.org");  // the board needs the date to check the server's certificate
}

void loop() {
  // Replace this with your sensor. Here: how strong the Wi-Fi is.
  thing.set("wifi_dbm", (int)WiFi.RSSI()).set("running_seconds", millis() / 1000).send();

  if (thing.overQuota()) {
    Serial.print("Limit reached: ");
    Serial.println(thing.limitReached());
  } else if (thing.pending() > 0) {
    Serial.println("Waiting for the network. It will be sent.");
  }
  delay(5000);
}
