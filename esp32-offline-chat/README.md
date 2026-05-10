# ESP32 Offline Local Chat

A complete plug-and-chat ESP32 project for an offline local messaging system.

Each ESP32 runs the same firmware:

- If it sees an existing `ESP-Mesh-Chat` Wi-Fi network, it joins it.
- If it does not see one, it creates `ESP-Mesh-Chat`.
- It serves a mobile-friendly web chat UI directly from the ESP32.
- It discovers peer ESP32 devices using UDP broadcast.
- It broadcasts chat messages to all ESP32 devices on the offline network.

No internet, router, cloud service, phone app, or external server is required.

## What You Get

- ESP32 soft AP fallback
- Automatic join-or-create Wi-Fi behavior
- UDP peer discovery
- UDP message broadcast
- Embedded web UI
- Live-ish updates using HTTP polling every second
- Recent messages stored in RAM
- Browser nickname support using local storage
- Peer list
- Connection status
- Serial debug output

This is intentionally not a full mesh network. It is a reliable first prototype where one ESP32 acts as the Wi-Fi access point and the other ESP32s join it.

## Required Hardware

- 2 or more ESP32 development boards
- USB cables
- Computer with PlatformIO or Arduino IDE
- Phone or laptop browser for the chat UI

No wiring is required.

## Required Software

### PlatformIO Option

Install PlatformIO:

[https://platformio.org/install](https://platformio.org/install)

This project uses only libraries included with the Arduino ESP32 core:

- `WiFi.h`
- `WebServer.h`
- `WiFiUdp.h`
- `ESPmDNS.h`

### Arduino IDE Option

Install Arduino IDE and the ESP32 board package:

[https://docs.espressif.com/projects/arduino-esp32/en/latest/installing.html](https://docs.espressif.com/projects/arduino-esp32/en/latest/installing.html)

Then open the firmware from:

```text
arduino_sketch/ESP_Offline_Chat/ESP_Offline_Chat.ino
```

The Arduino sketch includes the same firmware source used by PlatformIO.

## Upload With PlatformIO

From this folder:

```bash
cd /Users/ethansteider/Documents/Codex/2026-05-06/come-up-with-a-networking-project/esp32-offline-chat
pio run --target upload
pio device monitor
```

If you have multiple ESP32s connected, specify the upload port:

```bash
pio run --target upload --upload-port /dev/tty.usbserial-XXXX
pio run --target upload --upload-port /dev/tty.usbserial-YYYY
```

Upload the same firmware to every ESP32.

## Upload With Arduino IDE

1. Open Arduino IDE.
2. Install the ESP32 board package.
3. Select your board, usually **ESP32 Dev Module**.
4. Open:

   ```text
   arduino_sketch/ESP_Offline_Chat/ESP_Offline_Chat.ino
   ```

5. Select the correct USB port.
6. Click Upload.
7. Repeat for each ESP32.
8. Open Serial Monitor at `115200 baud`.

## How To Test With Two ESP32 Boards

1. Upload the same firmware to both ESP32 boards.
2. Power on ESP32 #1.
3. Watch Serial Monitor. It should say it created the AP:

   ```text
   Created AP. IP: 192.168.4.1
   HTTP server started.
   ```

4. Power on ESP32 #2.
5. It should find and join the first board:

   ```text
   Found chat AP...
   Connected. IP: 192.168.4.x
   ```

6. On your phone or laptop, connect Wi-Fi to:

   ```text
   SSID: ESP-Mesh-Chat
   Password: espchat123
   ```

7. Open the AP node:

   ```text
   http://192.168.4.1
   ```

8. To open a client node, use its Serial Monitor IP, such as:

   ```text
   http://192.168.4.2
   ```

9. Type a nickname, send messages, and verify that messages appear on browsers connected to different ESP32 boards.

If your browser forces HTTPS, manually type `http://` at the beginning of the address and disable HTTPS-only mode for local IP testing.

## Network Behavior

Every ESP32 boots the same way:

1. Scans for `ESP-Mesh-Chat`.
2. If found, joins as a Wi-Fi station.
3. If not found, starts a soft AP named `ESP-Mesh-Chat`.
4. Starts a web server on port `80`.
5. Starts UDP on port `4210`.
6. Broadcasts `HELLO` packets every 3 seconds.
7. Tracks discovered peers for 15 seconds after their last `HELLO`.
8. Broadcasts chat messages over UDP.
9. Browser polls `/api/messages` once per second for updates.

## API Endpoints

The ESP32 serves these endpoints:

```text
GET  /               Web UI
GET  /api/status     Device, network, IP, and peer list
GET  /api/messages   Recent messages
POST /api/send       Send a chat message
```

## UDP Packet Format

Discovery:

```text
HELLO|deviceId|deviceName|ip|rssi
```

Chat message:

```text
MSG|deviceId|messageId|sender|text
```

The code strips newlines and replaces `|` in user text so packets stay easy to parse.

## Limitations

- Messages are stored only in RAM and disappear on reset.
- There is no encryption beyond the Wi-Fi password.
- All ESP32s must be within range of the AP node.
- If two boards power up at exactly the same time, both may briefly create an AP. Reset one board after the first AP is visible.
- HTTP polling is used instead of WebSockets to keep dependencies minimal and reliability high.

## Files

```text
esp32-offline-chat/
  platformio.ini
  src/main.cpp
  arduino_sketch/ESP_Offline_Chat/ESP_Offline_Chat.ino
  README.md
```

