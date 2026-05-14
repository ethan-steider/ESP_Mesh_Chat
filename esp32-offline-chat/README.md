# ESP32 Offline Mesh Field Chat

A plug-and-play offline communication platform for ESP32 devices.

The firmware now uses **painlessMesh** to form a decentralized ESP32 mesh network. Each ESP32 also hosts a local captive-portal web chat UI for nearby phones and laptops.

Users only need to:

1. Power the ESP32 nodes.
2. Connect a phone/laptop to `ESP-Mesh-Chat`.
3. Open the captive portal or `http://192.168.4.1`.
4. Pick a nickname.
5. Chat across the mesh.

No internet, router, cloud service, or phone app is required.

## What Changed

This version replaces the earlier AP plus UDP relay architecture with a true ESP32 mesh backend:

- ESP32-to-ESP32 routing uses `painlessMesh`.
- Nodes automatically discover and connect to one another.
- Multi-hop communication is handled by the mesh library.
- Each node exposes a local Wi-Fi AP for nearby user devices.
- Users are browser sessions, not ESP node names.
- Multiple phones/laptops can connect to one ESP32 node at the same time.
- Mesh messages propagate across nodes automatically.

The first powered ESP32 naturally starts the mesh. Additional powered nodes join and extend it. The network is self-healing: when nodes leave or return, painlessMesh recalculates connections.

## Features

- Decentralized ESP32 mesh network
- Multi-hop node-to-node communication
- Local captive portal on every ESP32 node
- Dark-mode Discord/Signal-inspired web UI
- WebSocket live updates
- User nickname prompt on first connection
- Session-based users independent of ESP node names
- Multiple browser users per ESP32 node
- Global `general` room
- High-visibility `emergency` channel
- Password-protected `admin` channel
- Direct messages between user sessions
- User presence and online status
- Message delivery/read receipt plumbing
- Mesh-time-based timestamps
- Duplicate message suppression
- Temporary local message cache
- Admin diagnostics page

## Current Scope

Implemented as a practical working prototype:

- Mesh routing: painlessMesh
- User UI: embedded HTML/CSS/JavaScript
- Real-time browser link: WebSockets
- Persistence: ESP32 Preferences
- Admin password: `admin123`

Not yet implemented:

- End-to-end encryption
- File/image transfer
- Push-to-talk voice
- GPS-aware emergency metadata
- Battery monitoring
- OTA mesh firmware updates

## Hardware

- 2 or more ESP32 development boards
- USB cables or USB power banks
- Phone or laptop browser

No wiring is required.

## Required Libraries

PlatformIO installs these automatically from `platformio.ini`:

- `links2004/WebSockets`
- `painlessmesh/painlessMesh`
- `bblanchon/ArduinoJson`

painlessMesh also pulls its required dependencies, including AsyncTCP and TaskScheduler.

## Upload With PlatformIO

From the project folder:

```bash
cd /Users/ethansteider/Desktop/ESP_Chat/ESP_Mesh_Chat/esp32-offline-chat
pio run --target upload
pio device monitor
```

For multiple connected boards:

```bash
pio run --target upload --upload-port /dev/tty.usbserial-XXXX
pio run --target upload --upload-port /dev/tty.usbserial-YYYY
```

Upload the same firmware to every ESP32.

## Arduino IDE

Arduino IDE can work, but PlatformIO is recommended because it manages the mesh dependencies automatically.

If using Arduino IDE, install:

- ESP32 board package by Espressif
- WebSockets by Markus Sattler
- painlessMesh
- ArduinoJson
- TaskScheduler
- AsyncTCP

Open:

```text
arduino_sketch/ESP_Offline_Chat/ESP_Offline_Chat.ino
```

## Testing With Two ESP32 Boards

1. Upload the same firmware to both ESP32s.
2. Power ESP32 #1.
3. Power ESP32 #2.
4. Connect a phone/laptop to:

   ```text
   SSID: ESP-Mesh-Chat
   Password: espchat123
   ```

5. Open:

   ```text
   http://192.168.4.1
   ```

6. Enter a nickname.
7. Connect another phone/laptop to either node and enter a different nickname.
8. Send messages in `general`, `emergency`, DMs, and `admin`.

Admin channel password:

```text
admin123
```

## Testing Multi-Hop Behavior

Use three or more ESP32 boards.

1. Put node A near your phone/laptop.
2. Put node B within range of A.
3. Put node C within range of B but farther from A.
4. Connect a user to node A and another user to node C.
5. Send messages and watch Serial Monitor for mesh connection changes.

painlessMesh handles multi-hop routing and topology repair.

## User Model

ESP nodes and users are separate concepts.

- ESP node: physical mesh router and web server
- User: browser WebSocket session connected to a nearby ESP32

Nicknames belong to browser sessions. Multiple users can connect to the same ESP32 node simultaneously.

## Channels

### general

Default global chat room.

### emergency

High-visibility emergency channel. Emergency messages are styled differently and create notification badges in the UI.

### admin

Password-protected channel. The default password is:

```text
admin123
```

### Direct Messages

The sidebar lists connected users. Selecting a user opens a DM context.

## Mesh Message Flow

1. Browser sends a message to its nearby ESP32 over WebSocket.
2. ESP32 wraps the message as JSON.
3. ESP32 broadcasts it into painlessMesh.
4. Mesh routes the message across nodes.
5. Receiving nodes suppress duplicates by message ID.
6. Local browser clients receive the message over WebSocket.
7. Delivery/read receipts are sent back through the mesh.

## Admin Diagnostics

Open:

```text
http://192.168.4.1/admin
```

The admin page shows:

- node ID
- node name
- mesh SSID
- local AP IP
- uptime
- free heap
- mesh peer list
- local browser users
- message count
- mesh RX/TX counters
- duplicate count
- receipt counters

## Build Verification

The current firmware builds successfully with PlatformIO.

Recent build result:

```text
RAM:   23.7% used
Flash: 69.1% used
```

## Troubleshooting

### WebSocketsServer.h missing

Install `WebSockets by Markus Sattler`, or use PlatformIO.

### painlessMesh missing

Use PlatformIO:

```bash
pio run
```

It installs painlessMesh and dependencies automatically.

### Captive portal does not open

Manually open:

```text
http://192.168.4.1
```

If your browser forces HTTPS, disable HTTPS-only mode for this local address.

### Users do not appear

Check that each browser entered a nickname. Presence updates every few seconds.

### Nodes do not mesh

Check:

- same firmware on all boards
- same SSID/password/channel
- boards are within radio range of at least one other node
- Serial Monitor for mesh connection events

## Files

```text
esp32-offline-chat/
  platformio.ini
  src/main.cpp
  arduino_sketch/ESP_Offline_Chat/ESP_Offline_Chat.ino
  README.md
```

