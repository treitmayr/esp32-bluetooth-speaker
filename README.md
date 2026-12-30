ESP32 Bluetooth Speaker
======================

This project is based on the [ESP-IDF A2DP-SINK demo](https://github.com/espressif/esp-idf/tree/v6.1.1/examples/bluetooth/bluedroid/classic_bt/a2dp_sink_stream) with a number of changes:

* Volume control: Playback starts at a low level. If the connected device neither sets
  the volume nor subscribes to it within 3 seconds, the speaker switches to full level,
  assuming that the volume is adjusted on the device itself.
* Dithering to improve audio quality at lower volumes (kicking in at half the maximum volume).
* Automatic A2DP reconnection.
* Over-the-air updates with configurable update server (currently only via http, not https).

The first item is intended for putting the ESP32+DAC inside a closed speaker, but still
be able to update it.

The default settings assume the following I2S connections:

| ESP pin   | I2S signal   |
| :-------- | :----------- |
| GPIO22    | LRCK         |
| GPIO25    | DATA         |
| GPIO26    | BCK          |

This project is intended to be built using [PlatformIO](https://platformio.org/).

## Automatic A2DP reconnection

After a successful A2DP connection, the speaker stores the remote device's Bluetooth
address in NVS and attempts to reconnect to that device once at the next startup. Saving
the same address again does not rewrite NVS. A normal disconnect clears the saved address,
whereas an abnormal disconnect, such as temporary signal loss, keeps it. ESP-IDF does not
report whether a normal disconnect was initiated by the phone or the speaker, so either
can clear the saved address. Without a saved address, the speaker remains available for
manual pairing.

## Build variants

| Environment       | Result                             | How it gets onto the ESP32 |
| :---------------- | :--------------------------------- | :------------------------- |
| `lolin32`         | Speaker app without OTA updates    | Serial                     |
| `lolin32-factory` | Factory updater (no Bluetooth)     | Serial                     |
| `lolin32-ota`     | Speaker app with OTA updates       | Update server              |

Each environment has its own configuration file `sdkconfig.<environment>`. To change
settings such as the update URL or the I2S pins, run
`pio run -e <environment> -t menuconfig` and look for "A2DP Example Configuration".

## Factory and OTA images

The OTA setup uses the partition table in
[partitions_two_ota_small_factory.csv](partitions_two_ota_small_factory.csv), which
needs 4 MB of flash:

| Partition        | Size       | Contents                          |
| :--------------- | :--------- | :-------------------------------- |
| `factory`        | 832K       | Factory updater                   |
| `ota_0`, `ota_1` | 1600K each | Speaker app (current and new one) |

The **factory updater** is a minimal program which only connects to Wi-Fi, downloads the
speaker app into an OTA partition and reboots into it. It runs as long as there is no
usable speaker app.

The **speaker app** looks for an update at every start. It waits up to 5 seconds for the
Wi-Fi connection and then continues without an update check. A new image is written to
the OTA partition which is not currently in use.

An image counts as new if the `Last-Modified` header sent by the server differs from the
one of the last installed image, which is stored in flash.

If a freshly installed app restarts before it has finished setting up Bluetooth (or
started downloading another update), the bootloader rolls back to the previous app, or
to the factory updater if there is none. The broken image is not downloaded again, so
put a fixed (newer) image onto the server.

OTA updates only replace the speaker app. Changes to the bootloader, the partition table
or the factory updater need a serial connection.

## Local files with sensitive data

Two files are needed to build the project, but are not part of this repository. They are
listed in `.gitignore`; keep them private, never commit them, and copy them over (e.g.
from a secure backup) after a fresh checkout.

| File                        | Needed for              | Purpose                              |
| :-------------------------- | :---------------------- | :----------------------------------- |
| `data/wifi_credentials.txt` | all environments        | Wi-Fi network name and passphrase    |
| `copy-to-update-server.py`  | `lolin32-ota`           | Publishes the image after `-t upload` |

`data/wifi_credentials.txt` contains the SSID and the passphrase, separated by a space
or a newline (so neither may contain whitespace):

```
MyNetwork MySecretPassphrase
```

The network must use WPA2 or better. The credentials are also saved on the device and
are only replaced by those from the file if connecting fails.

`copy-to-update-server.py` is a PlatformIO
[extra script](https://docs.platformio.org/en/latest/scripting/index.html) which adds a
post action to the `upload` target. It depends on your update server.

**Note:** The credentials are compiled into the OTA and factory images in plain text.
Since the images are downloaded via unencrypted HTTP, anyone who can access the update
server or observe the download can read the Wi-Fi passphrase. Only serve the images
within a trusted network and do not share them.

## Prerequisites for OTA updates

* The [local files](#local-files-with-sensitive-data) described above.
* A web server (HTTP) which provides the image at the configured URL (default
  `http://update-server/esp32-bluetooth-speaker.bin`), answers `HEAD` requests and sends
  the `Last-Modified` header.

## Initial installation

This is needed once for a new device, and again whenever the partition table changes.

1. Build the speaker app and publish it on the update server. This does not touch a
   connected device:

   ```sh
   pio run -e lolin32-ota -t upload
   ```

2. Connect the ESP32 via USB, erase the flash and install the factory updater:

   ```sh
   pio run -e lolin32-factory -t erase
   pio run -e lolin32-factory -t upload
   ```

3. Watch the serial output while the updater downloads and starts the speaker app:

   ```sh
   pio device monitor -e lolin32-factory
   ```

Do not skip the erase step. Otherwise the stored `Last-Modified` value may survive, and
the updater would not download an image it considers already installed.

Erasing also removes all Bluetooth pairings, so devices have to be paired again.

## Updating the speaker app

Build and publish the new image, then power-cycle the speaker:

```sh
pio run -e lolin32-ota -t upload
```
