# Next Codex Prompt

Use this prompt to continue the ESP32 Offline Mesh Field Chat project in a new Codex session.

```text
Continue work on the ESP32 Offline Mesh Field Chat project.

Project path:
esp32-offline-chat/

Context:
This is an ESP32-based offline mesh messaging system. The firmware is in `src/main.cpp` and uses Arduino/PlatformIO. It now uses `painlessMesh` for ESP32-to-ESP32 decentralized multi-hop mesh routing. Each ESP32 also hosts a local captive-portal web UI over HTTP and a WebSocket server for nearby browser users.

Current architecture:
- ESP32 mesh backend: `painlessMesh`
- Browser live UI: `WebSocketsServer`
- Captive portal: `DNSServer` + `WebServer`
- JSON protocol: `ArduinoJson`
- Persistence: ESP32 `Preferences`
- Build system: PlatformIO
- Main firmware: `src/main.cpp`
- Config: `platformio.ini`
- Docs: `README.md`

Important behavior:
- Every ESP32 is a mesh node.
- `mesh.getNodeList()` shows peers only, excluding the local ESP32.
- With two ESP32 boards, `1 mesh peer(s)` means 2 total ESP32 nodes.
- Users are browser sessions, not ESP32 node names.
- Multiple browser users can connect to one ESP32 node.
- Messages move from `sending` to `sent` when queued into the mesh.
- Messages move to `delivered` or `read` when receipts are processed.
- The UI uses browser `localStorage` for session ID and nickname.
- Pages are served with no-cache headers to avoid stale JavaScript after flashing.

Recent bug fixes already applied:
- Fixed login modal showing for returning users.
- Fixed DM visibility operator precedence.
- Fixed message ownership in UI to use browser session ID.
- Added read receipts when received messages are rendered.
- Added local read-receipt handling for users on the same ESP32 node.
- Changed send status to `sent` once `mesh.sendBroadcast()` succeeds.
- Added Serial debug lines for send/receive/receipt events.
- Removed user-specific absolute paths from README.

Build command:
Use the project-local PlatformIO environment if global `pio` fails:

./.pio-venv-fresh/bin/pio run

Upload examples:

./.pio-venv-fresh/bin/pio run --target upload --upload-port <PORT_1>
./.pio-venv-fresh/bin/pio run --target upload --upload-port <PORT_2>

Known environment issue:
The global `pio` may fail with:
ImportError: cannot import name 'Serial' from 'serial'
Use `./.pio-venv-fresh/bin/pio` instead.

Current user-reported test state:
- Two ESP32 boards can show `1 mesh peer(s)`.
- Messages previously stayed stuck at `sending`; fixes were added but still need hardware validation on both boards.

Next priorities:
1. Hardware-validate message delivery between two ESP32s:
   - flash both boards
   - open Serial Monitor on both
   - confirm logs:
     - `Local send queued`
     - `Mesh chat received`
     - `Delivery receipt sent`
     - `Receipt received`
2. If messages still do not appear remotely, inspect whether `painlessMesh` receives chat JSON on the other node and whether the remote browser has registered a user session via `hello`.
3. Improve UI clarity:
   - show `total ESP32 nodes = peers + 1`
   - show separate mesh peer count, browser client count, and online user count
   - show a warning if no browser user is active on remote nodes, since receipts require active browser sessions
4. Consider replacing default hardcoded admin password with a setup flow or build-time config.
5. Keep runtime offline: no CDN, cloud, internet, or external web assets.
6. Keep README production-style: no local usernames or absolute machine-specific paths.

Before final response:
- Run PlatformIO build.
- Report whether it passes.
- Mention files changed.
```

