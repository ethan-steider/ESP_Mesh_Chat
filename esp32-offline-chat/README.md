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
- Modern dark-mode field console UI
- WebSocket live updates
- User nickname prompt on first connection
- Session-based users independent of ESP node names
- Multiple browser users per ESP32 node
- Browser-side end-to-end encrypted message bodies with a shared passphrase
- Separate total node, mesh peer, browser client, and online user counts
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
- Message body encryption: browser-side ChaCha20 stream encryption plus HMAC-SHA256 authentication, keyed from a shared passphrase
- Real-time browser link: WebSockets
- Persistence: ESP32 Preferences
- Admin password: build-time configurable, defaulting to `admin123`

Not yet implemented:

- Push-to-talk voice
- General file/image transfer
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
pio run --target upload
pio device monitor
```

For multiple connected boards:

```bash
pio run --target upload --upload-port <PORT_1>
pio run --target upload --upload-port <PORT_2>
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

For production use, override the default admin password at build time or change it before flashing devices:

```ini
build_flags = -D ESP_CHAT_ADMIN_PASSWORD=\"your-password\"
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
2. If E2E is enabled, the browser encrypts the message body before it leaves the browser.
3. ESP32 wraps the message as JSON.
4. ESP32 broadcasts it into painlessMesh.
5. Mesh routes the message across nodes.
6. Receiving nodes suppress duplicates by message ID.
7. Local browser clients receive the message over WebSocket and decrypt locally when they have the shared passphrase.
8. Delivery/read receipts are sent back through the mesh.

## End-to-End Encryption

The ESP32 nodes route ciphertext when users enable E2E in the browser UI. Message bodies and emergency payload details are encrypted before they leave the browser. Routing metadata remains visible to the mesh so the network can still deliver rooms, DMs, receipts, and presence.

Security boundaries:

- Protects message bodies from passive mesh nodes, persisted node history, and nearby users without the passphrase.
- Does not hide sender nickname, session IDs, room, message kind, timestamps, or delivery/read receipts.
- Does not protect against malicious firmware serving altered JavaScript, because the captive portal is delivered over local HTTP.
- For production-grade identity, add QR-code device pairing or a PAKE-based setup flow instead of manually sharing a passphrase.

## Voice, Image, And File Transfer Tradeoffs

Push-to-talk voice is possible, but it changes the product. Raw 8 kHz, 16-bit mono PCM is about 128 kbps before mesh overhead, which is too expensive for multi-hop Wi-Fi mesh. ADPCM can reduce this to roughly 32 kbps with low ESP32 compute cost, but still needs jitter buffers, packet loss handling, channel arbitration, and a different UX. Opus-class voice is not a good fit for this Arduino/painlessMesh firmware target.

Recommendation: do not add live push-to-talk yet. If voice is needed later, start with short store-and-forward voice notes using ADPCM and strict duration limits.

Image transfer is also possible but should be constrained. A small 320x240 JPEG can be 20-60 KB, which means dozens of mesh chunks plus acknowledgements and retries. That can block chat traffic on weak links. General file transfer is heavier still and needs chunk storage, deduplication, quotas, resumable ACKs, and a transfer queue.

Recommendation: keep this release text-first. Consider tiny low-priority attachments only after mesh delivery is proven on hardware.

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
Flash: 70.2% used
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
