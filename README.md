# Sensors Node

[Sensors Node](https://github.com/msmouni/sensors-node) is the MQTT-based sensor implementation for **ESP32-C3 microcontrollers**.

It uses the common sensor functionality provided by [libsensors](https://github.com/msmouni/libsensors) and communicates sensor measurements and commands using **MQTT over Wi-Fi**.

It provides a simple way to connect MCU-based sensors to the [Pi-Home](https://github.com/msmouni/pi-home-os) ecosystem.

<p align="center">
  <img src="docs/sensors.jpg" alt="ESP32-C3 board, OLED showing the IP address, MQTT status and measurements, BMP280 and HTU21D sensors" width="342">
  <img src="docs/web.png" alt="Web page of the board: status, WiFi and MQTT settings, and a firmware update in progress" width="220">
</p>

## Configuration

The WiFi network, the MQTT broker, the topic and the publish period are set from a web page served by the board. The user is `admin`. The password is generated on the first start; it is shown on the OLED while the setup network is open, and printed on the serial port.

- **First use, or WiFi out of reach:** after 1 minute at most, the board opens its own WiFi network, `sensors-node-XXXX`. Connect to it with the password shown on the OLED, then open `http://192.168.4.1`.
- **Already connected:** open `http://<IP shown on the OLED>`.
- **To force the setup network**, for example to read a forgotten password: press the RST button 3 times, about 2 seconds apart. It stays open for 10 minutes.

The page uses plain HTTP: only use it on a network that you trust.

The first flash of this version must be done over USB, on a board with 4 MB of flash. If there is already an `sdkconfig` from an older version, delete it first (it contains your WiFi settings) to use the new partition table.

## Firmware update

Once this version is installed over USB, the next ones can be installed over WiFi: in the "Firmware" section of the same page, choose `build/sensors-node.bin`. The settings are kept.

Or from the command line (it asks for the password):

```sh
curl -u admin -H "Content-Type: application/octet-stream" \
     --data-binary @build/sensors-node.bin http://<IP shown on the OLED>/api/firmware
```

Keep the board powered for 1 minute after the restart. The new firmware is only confirmed then: if it is reset or crashes before, the board goes back to the previous version.
