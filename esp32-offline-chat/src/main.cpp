#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include <ESPmDNS.h>

// Offline chat network settings.
// The first powered ESP32 creates this AP. Later ESP32s join it automatically.
static const char *CHAT_SSID = "ESP-Mesh-Chat";
static const char *CHAT_PASSWORD = "espchat123";
static const uint8_t CHAT_CHANNEL = 6;

// UDP is used for device discovery and ESP-to-ESP message broadcast.
static const uint16_t UDP_PORT = 4210;
static const uint32_t HELLO_INTERVAL_MS = 3000;
static const uint32_t PEER_TIMEOUT_MS = 15000;
static const uint32_t WIFI_RECHECK_MS = 10000;

// Store recent messages and peers in RAM. This keeps the project simple and
// avoids flash wear.
static const int MAX_MESSAGES = 40;
static const int MAX_PEERS = 16;

WebServer server(80);
WiFiUDP udp;

String deviceId;
String deviceName;
String userNick;
bool isAccessPoint = false;

uint32_t lastHelloMs = 0;
uint32_t lastWiFiCheckMs = 0;
uint32_t networkMessageCounter = 0;
uint32_t webMessageCounter = 0;

struct ChatMessage {
  uint32_t id;
  uint32_t networkId;
  uint32_t ms;
  String sender;
  String text;
  String origin;
};

struct PeerInfo {
  String id;
  String name;
  IPAddress ip;
  int32_t rssi;
  uint32_t lastSeenMs;
};

ChatMessage messages[MAX_MESSAGES];
int messageStart = 0;
int messageCount = 0;

PeerInfo peers[MAX_PEERS];
int peerCount = 0;

// Embedded mobile-friendly web UI.
const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP Offline Chat</title>
<style>
:root{font-family:Arial,sans-serif;color:#17211f;background:#eef3f5}
body{margin:0}
header{background:#153f3a;color:white;padding:14px 16px}
h1{font-size:20px;margin:0}
main{max-width:760px;margin:0 auto;padding:12px}
.panel{background:white;border:1px solid #d7e0e2;border-radius:8px;margin:10px 0;padding:12px}
.row{display:flex;gap:8px;align-items:center}
.row>*{min-width:0}
input,button{font-size:16px;border-radius:6px;border:1px solid #b9c5c7;padding:10px}
button{background:#17614e;color:white;border-color:#17614e;font-weight:700}
button:disabled{background:#8aa19b;border-color:#8aa19b}
#messages{height:54vh;overflow:auto;background:#f8fbfb}
.msg{padding:8px 0;border-bottom:1px solid #e4ebec}
.meta{font-size:12px;color:#5f6c6a;margin-bottom:3px}
.text{white-space:pre-wrap;word-break:break-word}
#chatText{flex:1}
.status{font-size:13px;color:#40504d;line-height:1.45}
.peers{font-size:13px;color:#40504d}
.pill{display:inline-block;background:#e3ece9;border:1px solid #cad8d5;border-radius:999px;padding:4px 8px;margin:3px}
</style>
</head>
<body>
<header><h1>ESP Offline Chat</h1></header>
<main>
  <section class="panel status">
    <div><strong>Device:</strong> <span id="device">...</span></div>
    <div><strong>Network:</strong> <span id="network">...</span></div>
    <div><strong>Address:</strong> <span id="address">...</span></div>
  </section>

  <section class="panel">
    <div class="row">
      <input id="nick" maxlength="24" placeholder="Nickname">
      <button id="saveNick">Set</button>
    </div>
  </section>

  <section class="panel peers">
    <strong>Discovered peers</strong>
    <div id="peers">Searching...</div>
  </section>

  <section class="panel" id="messages"></section>

  <section class="panel">
    <div class="row">
      <input id="chatText" maxlength="220" placeholder="Type a message">
      <button id="send">Send</button>
    </div>
  </section>
</main>
<script>
const deviceEl=document.getElementById('device');
const networkEl=document.getElementById('network');
const addressEl=document.getElementById('address');
const peersEl=document.getElementById('peers');
const messagesEl=document.getElementById('messages');
const textEl=document.getElementById('chatText');
const nickEl=document.getElementById('nick');
let lastId=0;
let nickname=localStorage.getItem('espChatNick')||'';
nickEl.value=nickname;

function esc(s){return String(s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
function clock(ms){const s=Math.floor(ms/1000);const m=Math.floor(s/60);return 'T+'+m+'m '+(s%60)+'s';}

async function loadStatus(){
  const r=await fetch('/api/status');
  const s=await r.json();
  deviceEl.textContent=s.deviceName;
  networkEl.textContent=s.mode+' on '+s.ssid;
  addressEl.textContent=s.ip+' / '+s.host+'.local';
  if(!nickname){
    nickname=s.deviceName;
    nickEl.value=nickname;
    localStorage.setItem('espChatNick', nickname);
  }
  peersEl.innerHTML=s.peers.length?s.peers.map(p=>`<span class="pill">${esc(p.name)} ${esc(p.ip)}</span>`).join(' '):'No peers yet';
}

async function loadMessages(){
  const r=await fetch('/api/messages?since='+lastId);
  const data=await r.json();
  if(!data.messages.length)return;
  const atBottom=messagesEl.scrollTop+messagesEl.clientHeight+40>=messagesEl.scrollHeight;
  for(const m of data.messages){
    lastId=Math.max(lastId,m.id);
    const div=document.createElement('div');
    div.className='msg';
    div.innerHTML=`<div class="meta">${esc(m.sender)} · ${clock(m.ms)}</div><div class="text">${esc(m.text)}</div>`;
    messagesEl.appendChild(div);
  }
  while(messagesEl.children.length>80)messagesEl.removeChild(messagesEl.firstChild);
  if(atBottom)messagesEl.scrollTop=messagesEl.scrollHeight;
}

async function sendMessage(){
  const text=textEl.value.trim();
  if(!text)return;
  document.getElementById('send').disabled=true;
  try{
    await fetch('/api/send',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:'nick='+encodeURIComponent(nickname||'Guest')+'&text='+encodeURIComponent(text)});
    textEl.value='';
    await loadMessages();
  }finally{
    document.getElementById('send').disabled=false;
    textEl.focus();
  }
}

document.getElementById('saveNick').onclick=()=>{
  nickname=nickEl.value.trim()||'Guest';
  localStorage.setItem('espChatNick',nickname);
};
document.getElementById('send').onclick=sendMessage;
textEl.addEventListener('keydown',e=>{if(e.key==='Enter')sendMessage();});

loadStatus();
loadMessages();
setInterval(loadStatus,3000);
setInterval(loadMessages,1000);
</script>
</body>
</html>
)HTML";

String jsonEscape(const String &input) {
  String out;
  out.reserve(input.length() + 8);
  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c == '\\' || c == '"') {
      out += '\\';
      out += c;
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\r') {
      out += "\\r";
    } else if ((uint8_t)c < 32) {
      out += ' ';
    } else {
      out += c;
    }
  }
  return out;
}

String urlDecode(const String &input) {
  String out;
  out.reserve(input.length());
  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c == '+') {
      out += ' ';
    } else if (c == '%' && i + 2 < input.length()) {
      char hex[3] = {input[i + 1], input[i + 2], 0};
      out += (char)strtol(hex, nullptr, 16);
      i += 2;
    } else {
      out += c;
    }
  }
  return out;
}

String udpField(const String &input) {
  String out = input;
  out.replace("|", "/");
  out.replace("\r", " ");
  out.replace("\n", " ");
  return out;
}

String ipToString(IPAddress ip) {
  return String(ip[0]) + "." + String(ip[1]) + "." + String(ip[2]) + "." + String(ip[3]);
}

IPAddress localIP() {
  return isAccessPoint ? WiFi.softAPIP() : WiFi.localIP();
}

IPAddress broadcastIP() {
  if (isAccessPoint) {
    return IPAddress(192, 168, 4, 255);
  }
  IPAddress ip = WiFi.localIP();
  IPAddress subnet = WiFi.subnetMask();
  return IPAddress(
    ip[0] | ~subnet[0],
    ip[1] | ~subnet[1],
    ip[2] | ~subnet[2],
    ip[3] | ~subnet[3]
  );
}

String makeDeviceId() {
  uint64_t mac = ESP.getEfuseMac();
  char buf[13];
  snprintf(buf, sizeof(buf), "%04X%08X", (uint16_t)(mac >> 32), (uint32_t)mac);
  return String(buf);
}

void addMessage(const String &sender, const String &text, const String &origin, uint32_t networkId = 0) {
  uint32_t id = ++webMessageCounter;
  int index = (messageStart + messageCount) % MAX_MESSAGES;
  if (messageCount == MAX_MESSAGES) {
    index = messageStart;
    messageStart = (messageStart + 1) % MAX_MESSAGES;
  } else {
    messageCount++;
  }

  messages[index].id = id;
  messages[index].networkId = networkId;
  messages[index].ms = millis();
  messages[index].sender = sender.substring(0, 32);
  messages[index].text = text.substring(0, 240);
  messages[index].origin = origin;
}

bool messageSeen(const String &origin, uint32_t networkId) {
  for (int i = 0; i < messageCount; i++) {
    int index = (messageStart + i) % MAX_MESSAGES;
    if (messages[index].origin == origin && messages[index].networkId == networkId) {
      return true;
    }
  }
  return false;
}

void upsertPeer(const String &id, const String &name, IPAddress ip, int32_t rssi) {
  if (id == deviceId) {
    return;
  }

  for (int i = 0; i < peerCount; i++) {
    if (peers[i].id == id) {
      peers[i].name = name;
      peers[i].ip = ip;
      peers[i].rssi = rssi;
      peers[i].lastSeenMs = millis();
      return;
    }
  }

  if (peerCount < MAX_PEERS) {
    peers[peerCount] = {id, name, ip, rssi, millis()};
    peerCount++;
  }
}

void prunePeers() {
  uint32_t now = millis();
  for (int i = 0; i < peerCount;) {
    if (now - peers[i].lastSeenMs > PEER_TIMEOUT_MS) {
      for (int j = i; j < peerCount - 1; j++) {
        peers[j] = peers[j + 1];
      }
      peerCount--;
    } else {
      i++;
    }
  }
}

void sendUdpLine(const String &line) {
  IPAddress dest = broadcastIP();
  udp.beginPacket(dest, UDP_PORT);
  udp.print(line);
  udp.endPacket();
}

void sendHello() {
  int32_t rssi = isAccessPoint ? 0 : WiFi.RSSI();
  String line = "HELLO|" + deviceId + "|" + udpField(deviceName) + "|" + ipToString(localIP()) + "|" + String(rssi);
  sendUdpLine(line);
}

void broadcastChat(const String &sender, const String &text, uint32_t id) {
  String line = "MSG|" + deviceId + "|" + String(id) + "|" + udpField(sender) + "|" + udpField(text);
  sendUdpLine(line);
}

void processUdp() {
  int packetSize = udp.parsePacket();
  if (!packetSize) {
    return;
  }

  String line;
  while (udp.available()) {
    char c = (char)udp.read();
    if (c >= 32 || c == '\n' || c == '\r') {
      line += c;
    }
  }
  line.trim();

  int p1 = line.indexOf('|');
  if (p1 < 0) {
    return;
  }
  String type = line.substring(0, p1);

  if (type == "HELLO") {
    int p2 = line.indexOf('|', p1 + 1);
    int p3 = line.indexOf('|', p2 + 1);
    int p4 = line.indexOf('|', p3 + 1);
    if (p2 < 0 || p3 < 0 || p4 < 0) {
      return;
    }
    String id = line.substring(p1 + 1, p2);
    String name = line.substring(p2 + 1, p3);
    String ipText = line.substring(p3 + 1, p4);
    int32_t rssi = line.substring(p4 + 1).toInt();
    IPAddress ip;
    ip.fromString(ipText);
    upsertPeer(id, name, ip, rssi);
  } else if (type == "MSG") {
    int p2 = line.indexOf('|', p1 + 1);
    int p3 = line.indexOf('|', p2 + 1);
    int p4 = line.indexOf('|', p3 + 1);
    if (p2 < 0 || p3 < 0 || p4 < 0) {
      return;
    }
    String origin = line.substring(p1 + 1, p2);
    uint32_t id = line.substring(p2 + 1, p3).toInt();
    String sender = line.substring(p3 + 1, p4);
    String text = line.substring(p4 + 1);
    if (origin != deviceId && !messageSeen(origin, id)) {
      addMessage(sender, text, origin, id);
      Serial.printf("RX chat from %s: %s\n", sender.c_str(), text.c_str());
    }
  }
}

bool connectToExistingNetwork() {
  Serial.printf("Scanning for %s...\n", CHAT_SSID);
  int count = WiFi.scanNetworks();
  int bestIndex = -1;
  int bestRssi = -999;

  for (int i = 0; i < count; i++) {
    if (WiFi.SSID(i) == CHAT_SSID && WiFi.RSSI(i) > bestRssi) {
      bestIndex = i;
      bestRssi = WiFi.RSSI(i);
    }
  }

  if (bestIndex < 0) {
    Serial.println("No existing chat AP found.");
    return false;
  }

  Serial.printf("Found chat AP, RSSI %d dBm. Joining...\n", bestRssi);
  WiFi.mode(WIFI_STA);
  WiFi.begin(CHAT_SSID, CHAT_PASSWORD);

  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    isAccessPoint = false;
    Serial.print("Connected. IP: ");
    Serial.println(WiFi.localIP());
    return true;
  }

  Serial.println("Could not join AP.");
  WiFi.disconnect(true);
  return false;
}

void startAccessPoint() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(CHAT_SSID, CHAT_PASSWORD, CHAT_CHANNEL);
  isAccessPoint = true;
  Serial.print("Created AP. IP: ");
  Serial.println(WiFi.softAPIP());
}

void setupWiFi() {
  WiFi.persistent(false);
  WiFi.setSleep(false);
  WiFi.mode(WIFI_STA);
  delay(200);

  if (!connectToExistingNetwork()) {
    startAccessPoint();
  }
}

void setupMDNS() {
  String host = "esp-chat-" + deviceId.substring(deviceId.length() - 4);
  host.toLowerCase();
  if (MDNS.begin(host.c_str())) {
    MDNS.addService("http", "tcp", 80);
    Serial.print("mDNS: http://");
    Serial.print(host);
    Serial.println(".local");
  } else {
    Serial.println("mDNS start failed.");
  }
}

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleStatus() {
  String host = "esp-chat-" + deviceId.substring(deviceId.length() - 4);
  host.toLowerCase();
  String json = "{";
  json += "\"deviceId\":\"" + jsonEscape(deviceId) + "\",";
  json += "\"deviceName\":\"" + jsonEscape(deviceName) + "\",";
  json += "\"mode\":\"" + String(isAccessPoint ? "Access Point" : "Client") + "\",";
  json += "\"ssid\":\"" + String(CHAT_SSID) + "\",";
  json += "\"ip\":\"" + ipToString(localIP()) + "\",";
  json += "\"host\":\"" + host + "\",";
  json += "\"peers\":[";
  for (int i = 0; i < peerCount; i++) {
    if (i) {
      json += ",";
    }
    json += "{\"id\":\"" + jsonEscape(peers[i].id) + "\",";
    json += "\"name\":\"" + jsonEscape(peers[i].name) + "\",";
    json += "\"ip\":\"" + ipToString(peers[i].ip) + "\",";
    json += "\"rssi\":" + String(peers[i].rssi) + "}";
  }
  json += "]}";
  server.send(200, "application/json", json);
}

void handleMessages() {
  uint32_t since = server.hasArg("since") ? server.arg("since").toInt() : 0;
  String json = "{\"messages\":[";
  bool first = true;
  for (int i = 0; i < messageCount; i++) {
    int index = (messageStart + i) % MAX_MESSAGES;
    if (messages[index].id <= since) {
      continue;
    }
    if (!first) {
      json += ",";
    }
    first = false;
    json += "{\"id\":" + String(messages[index].id) + ",";
    json += "\"ms\":" + String(messages[index].ms) + ",";
    json += "\"sender\":\"" + jsonEscape(messages[index].sender) + "\",";
    json += "\"text\":\"" + jsonEscape(messages[index].text) + "\"}";
  }
  json += "]}";
  server.send(200, "application/json", json);
}

void handleSend() {
  if (!server.hasArg("text")) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"missing text\"}");
    return;
  }

  String nick = server.hasArg("nick") ? server.arg("nick") : userNick;
  String text = server.arg("text");
  nick.trim();
  text.trim();

  if (nick.length() == 0) {
    nick = deviceName;
  }
  if (text.length() == 0) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"empty text\"}");
    return;
  }

  uint32_t id = ++networkMessageCounter;
  addMessage(nick, text, deviceId, id);
  broadcastChat(nick, text, id);
  Serial.printf("TX chat from %s: %s\n", nick.c_str(), text.c_str());
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleNotFound() {
  server.send(404, "text/plain", "Not found");
}

void setupWebServer() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/messages", HTTP_GET, handleMessages);
  server.on("/api/send", HTTP_POST, handleSend);
  server.onNotFound(handleNotFound);
  server.begin();
  Serial.println("HTTP server started.");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("ESP Offline Chat starting...");

  deviceId = makeDeviceId();
  deviceName = "ESP-" + deviceId.substring(deviceId.length() - 4);
  userNick = deviceName;

  setupWiFi();
  setupMDNS();
  udp.begin(UDP_PORT);
  setupWebServer();

  addMessage("System", "Chat node started: " + deviceName, deviceId);
  sendHello();
}

void loop() {
  server.handleClient();
  processUdp();
  prunePeers();

  uint32_t now = millis();
  if (now - lastHelloMs > HELLO_INTERVAL_MS) {
    lastHelloMs = now;
    sendHello();
  }

  // If a client node loses the AP, try to recover by rescanning. The AP node
  // stays AP-only to keep the local network stable.
  if (!isAccessPoint && now - lastWiFiCheckMs > WIFI_RECHECK_MS) {
    lastWiFiCheckMs = now;
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("Wi-Fi lost. Reconnecting...");
      setupWiFi();
      setupMDNS();
    }
  }
}
