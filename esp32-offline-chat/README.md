# ESP32 Offline Resilient Field Chat

An offline local chat system for two or more ESP32 boards.

Each ESP32 runs the same firmware:

- If it sees `ESP-Mesh-Chat`, it joins as a Wi-Fi client.
- If it does not see `ESP-Mesh-Chat`, it creates the access point.
- It serves a mobile-friendly web UI directly from the ESP32.
- It discovers peers with UDP broadcast.
- It relays messages with TTL-based flood forwarding.
- It tracks ACK-based delivery state.
- It stores recent local history in flash.

No internet, router, cloud server, phone app, or external web assets are required at runtime.

## Features

- Join-or-create ESP32 Wi-Fi network
- Captive portal DNS on the AP node
- Captive portal node directory so users can choose the AP or a client ESP32
- WebSocket live message updates
- UDP peer discovery
- Flood-based message relay with TTL
- Duplicate suppression using `(originNodeId, messageId)`
- Per-peer ACKs for local sent messages
- Delivery states: `sending`, `delivered`, `partial`, `failed`, `sent`
- Rooms: `general`, `field`, `admin`
- Persistent ESP32 device nickname
- Persistent recent message history
- Clear-history button
- Admin diagnostics page
- Serial Monitor debug output

This is not a full route-table mesh. It is a practical resilient field-chat prototype using broadcast, relay, TTL, ACKs, and duplicate suppression.

## Hardware

- 2 or more ESP32 development boards
- USB cables or USB power banks
- Phone or laptop browser

No wiring is required.

## Required Libraries

The project uses the Arduino ESP32 core plus one WebSocket library:

- `WiFi.h`
- `WebServer.h`
- `WiFiUdp.h`
- `ESPmDNS.h`
- `DNSServer.h`
- `Preferences.h`
- `links2004/WebSockets`

PlatformIO installs the WebSocket dependency from `platformio.ini`.

## Upload With PlatformIO

From this folder:

```bash
cd /Users/ethansteider/Desktop/ESP_chat/ESP_Mesh_Chat/esp32-offline-chat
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

Arduino IDE is still possible, but you must install the ESP32 board package and the `WebSockets` library by Markus Sattler.

Open:

```text
arduino_sketch/ESP_Offline_Chat/ESP_Offline_Chat.ino
```

Select an ESP32 board, upload, and open Serial Monitor at `115200 baud`.

## Test With Two ESP32 Boards

1. Upload the same firmware to both ESP32 boards.
2. Power ESP32 #1.
3. Serial Monitor should show:

   ```text
   Created AP. IP: 192.168.4.1
   HTTP and WebSocket servers started.
   ```

4. Power ESP32 #2.
5. It should join the AP:

   ```text
   Found chat AP...
   Joined AP. IP: 192.168.4.x
   ```

6. Connect your phone or laptop Wi-Fi to:

   ```text
   SSID: ESP-Mesh-Chat
   Password: espchat123
   ```

7. Open:

   ```text
   http://192.168.4.1
   ```

8. If the phone captive portal opens automatically, it opens the node directory:

   ```text
   http://192.168.4.1/portal
   ```

   Choose the ESP32 node you want that browser to control.

9. To open a client node directly, use its Serial Monitor IP, for example:

   ```text
   http://192.168.4.2
   ```

10. Send messages from browsers connected to different ESP32 pages. Messages should appear live without manual refresh.

## Test With Three ESP32 Boards

1. Upload the same firmware to all three boards.
2. Start the AP node first.
3. Start the other two nodes.
4. Open the UI for at least two nodes.
5. Send messages in different rooms.
6. Watch Serial Monitor for:

   ```text
   Peer discovered
   RX chat
   Relayed msg
   ACK from
   ```

The relay system rebroadcasts newly seen messages with TTL decremented. Duplicate messages are ignored.

## How Networking Works

### Join Or Create Wi-Fi

At boot, every ESP32 scans for `ESP-Mesh-Chat`.

- If found, it joins as a station.
- If not found, it creates the AP on channel 6.

The AP node also runs captive portal DNS so many phones will offer to open the chat page automatically.

Captive portal opens:

```text
http://192.168.4.1/portal
```

That page lists the AP node and all discovered client ESP32 nodes. This prevents every browser from being forced into the same AP chat page. If a client node is not listed yet, keep the portal open for a few seconds; it refreshes while HELLO discovery runs.

### UDP Discovery

Every node broadcasts a HELLO packet every 3 seconds:

```text
HELLO|deviceId|deviceName|ip|rssi
```

Peers expire if no HELLO is seen for 18 seconds.

### Message Relay And TTL

Messages use this packet shape:

```text
MSG|originNodeId|messageId|senderNickname|room|uptimeMs|ttl|text
```

When a node receives a new message:

1. It checks `(originNodeId, messageId)`.
2. If already seen, it drops the duplicate.
3. If new, it stores and displays the message.
4. It sends an ACK.
5. If TTL is greater than zero, it rebroadcasts the message with TTL minus one.

This gives simple resilient flood routing without maintaining route tables.

### ACK Delivery Status

ACK packets use:

```text
ACK|ackFromNodeId|originNodeId|messageId|ttl
```

For messages sent from the local ESP32, the sender snapshots the current peer list. Each peer that receives the message sends an ACK. The UI shows:

- `sending`: waiting for ACKs
- `delivered`: all known peers ACKed
- `partial`: some peers ACKed but retries ended
- `failed`: no peers ACKed after retries
- `sent`: no peers were known when sent

### Persistent History

The last 100 messages are stored in ESP32 Preferences flash storage. Writes are delayed briefly after changes to avoid writing flash on every loop iteration.

The web UI has a clear-history button. History is local to each ESP32.

### Device Nickname

The web UI can rename the local ESP32 device. The nickname is stored with Preferences and advertised in HELLO packets after reboot.

## Web UI

The UI is embedded in firmware and served from the ESP32.

It includes:

- Chat window
- Room selector
- Message input
- Send button
- Device nickname editor
- Peer list
- WebSocket connection status
- Delivery status for local messages
- Admin page link

## Admin Page

Open:

```text
http://192.168.4.1/admin
```

Or use a client node IP:

```text
http://192.168.4.x/admin
```

The admin page shows:

- node ID
- nickname
- Wi-Fi mode
- SSID
- local IP
- mDNS hostname
- uptime
- free heap
- peer count
- peer table
- message count
- duplicate packet count
- UDP sent/received
- ACK sent/received
- relay count
- retry/failure count
- connected WebSocket clients

## Troubleshooting

### Cannot open page because of HTTPS-only mode

The ESP32 serves plain HTTP, not HTTPS. Use:

```text
http://192.168.4.1
```

Disable HTTPS-only mode for local IP testing if your browser forces HTTPS.

### Phone does not show captive portal

Captive portal behavior depends on the phone OS and browser. Connect to `ESP-Mesh-Chat` manually and open:

```text
http://192.168.4.1/portal
```

Then choose the ESP32 node you want to use. Opening `http://192.168.4.1` directly still opens the AP node chat page.

### Two ESP32s both created APs

This can happen if both boards boot at the same time before either AP is visible. Leave one powered, then reset the other boards.

### No peers discovered

Check:

- All boards use the same firmware.
- All boards are connected to `ESP-Mesh-Chat`.
- Boards are within Wi-Fi range.
- Serial Monitor shows HELLO traffic and peer discovery.

### Messages not delivered

If delivery stays `sending` or becomes `failed`, the sender did not receive ACKs from known peers. Check peer range, reset stale nodes, or wait for the peer list to update.

### PlatformIO build issues

If PlatformIO cannot import `serial.Serial`, install `pyserial` in the Python environment used by PlatformIO. A project-local virtual environment also works.

If the WebSocket library is missing, run:

```bash
pio pkg install
```

Then rebuild:

```bash
pio run
```

## Files

```text
esp32-offline-chat/
  platformio.ini
  src/main.cpp
  arduino_sketch/ESP_Offline_Chat/ESP_Offline_Chat.ino
  README.md
```
