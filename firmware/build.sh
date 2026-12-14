#!/usr/bin/env bash
# Builds the program "Put it on my board" writes, once for each board and sensor, with arduino-cli:
#   out/esp32-dht22.bin  out/esp32-dht11.bin  out/esp32-none.bin
#   out/esp8266-dht22.bin  out/esp8266-dht11.bin  out/esp8266-none.bin
# and, for the phone's Bluetooth hand-off (spec 063), the ESP32 ones once more with Bluetooth setup in
# them (out/esp32-<sensor>-ble.bin): a bigger program, so with the layout that leaves it more room.
# Each is one image, written from the start of the board's memory.
# The same programs as a Space sends them to boards that already run (spec 069) are in out/updates/
# (the program alone, without the boot loader): those are the files to upload as firmware.
# BOODSKAP_FIRMWARE_VERSION=1.2.0 firmware/build.sh says which version they call themselves (1.0.0
# when it is not set). CI runs this
# (.github/workflows/firmware.yml); to run it yourself, install arduino-cli first.
set -euo pipefail
cd "$(dirname "$0")"
ESP8266_INDEX=https://arduino.esp8266.com/stable/package_esp8266com_index.json

arduino-cli core update-index --additional-urls "$ESP8266_INDEX"
arduino-cli core install esp32:esp32
arduino-cli core install esp8266:esp8266 --additional-urls "$ESP8266_INDEX"
arduino-cli lib install PubSubClient "DHT sensor library" "Adafruit Unified Sensor"

version="${BOODSKAP_FIRMWARE_VERSION:-1.0.0}"
if [[ ! "$version" =~ ^[A-Za-z0-9._-]{1,24}$ ]]; then echo "FAILED: \"$version\" is not a version (1 to 24 letters, digits, dots, underscores, dashes)"; exit 1; fi
mkdir -p out out/updates
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for board in esp32 esp8266; do
  case "$board" in
    esp32) fqbn=esp32:esp32:esp32 ;;
    esp8266) fqbn=esp8266:esp8266:nodemcuv2 ;;
  esac
  for sensor in dht22 dht11 none; do
    case "$sensor" in
      dht22) flag=-DBOODSKAP_SENSOR_DHT22 ;;
      dht11) flag=-DBOODSKAP_SENSOR_DHT11 ;;
      none) flag=-DBOODSKAP_NO_SENSOR ;;
    esac
    flag="$flag -DBOODSKAP_FIRMWARE_VERSION=$version"
    build="$work/$board-$sensor"
    arduino-cli compile --fqbn "$fqbn" --library .. --build-property "compiler.cpp.extra_flags=$flag" --output-dir "$build" BoodskapBoard
    # ESP32: the image with the boot loader and the partition table in it, which starts at 0.
    # ESP8266: its one image already starts at 0.
    if [ "$board" = esp32 ]; then image="$build/BoodskapBoard.ino.merged.bin"; else image="$build/BoodskapBoard.ino.bin"; fi
    if [ ! -s "$image" ]; then echo "FAILED: $board with $sensor made no image at $image"; exit 1; fi
    cp "$image" "out/$board-$sensor.bin"
    cp "$build/BoodskapBoard.ino.bin" "out/updates/$board-$sensor.bin"
    echo "$board-$sensor.bin: $(wc -c < "out/$board-$sensor.bin" | tr -d ' ') bytes"
    if [ "$board" = esp32 ]; then
      build="$work/$board-$sensor-ble"
      arduino-cli compile --fqbn "$fqbn:PartitionScheme=min_spiffs" --library .. --build-property "compiler.cpp.extra_flags=$flag -DBOODSKAP_BLE_SETUP" --output-dir "$build" BoodskapBoard
      image="$build/BoodskapBoard.ino.merged.bin"
      if [ ! -s "$image" ]; then echo "FAILED: $board with $sensor and Bluetooth made no image at $image"; exit 1; fi
      cp "$image" "out/$board-$sensor-ble.bin"
      cp "$build/BoodskapBoard.ino.bin" "out/updates/$board-$sensor-ble.bin"
      echo "$board-$sensor-ble.bin: $(wc -c < "out/$board-$sensor-ble.bin" | tr -d ' ') bytes"
    fi
  done
done
