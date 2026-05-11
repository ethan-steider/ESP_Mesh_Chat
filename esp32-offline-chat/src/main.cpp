#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <WiFiUdp.h>
#include <ESPmDNS.h>
#include <DNSServer.h>
#include <Preferences.h>

// Offline Resilient Field Chat System
// Same firmware on every ESP32:
// 1. Join ESP-Mesh-Chat if it already exists.
// 2. Otherwise create ESP-Mesh-Chat as a soft AP.
// 3. Serve an offline web UI.
// 4. Discover peers with UDP HELLO packets.
// 5. Flood chat messages with TTL and duplicate suppression.
// 6. Track ACKs and delivery status for locally sent messages.

static const char *CHAT_SSID = "ESP-Mesh-Chat";
static const char *CHAT_PASSWORD = "espchat123";
static const uint8_t CHAT_CHANNEL = 6;

static const uint16_t HTTP_PORT = 80;
static const uint16_t WS_PORT = 81;
static const uint16_t UDP_PORT = 4210;
static const uint16_t DNS_PORT = 53;

static const uint32_t HELLO_INTERVAL_MS = 3000;
static const uint32_t PEER_TIMEOUT_MS = 18000;
static const uint32_t WIFI_RECHECK_MS = 10000;
static const uint32_t RETRY_INTERVAL_MS = 1800;
static const uint32_t HISTORY_SAVE_DELAY_MS = 2500;

static const uint8_t DEFAULT_TTL = 4;
static const uint8_t ACK_TTL = 4;
static const uint8_t MAX_RETRIES = 4;

static const int MAX_MESSAGES = 100;
static const int MAX_PEERS = 16;
static const int MAX_OUTBOX = 12;
static const int MAX_SEEN = 140;
static const int MAX_TEXT_LEN = 220;
static const int MAX_NAME_LEN = 24;
static const int MAX_ROOM_LEN = 16;

WebServer server(HTTP_PORT);
WebSocketsServer webSocket(WS_PORT);
WiFiUDP udp;
DNSServer dnsServer;
Preferences cfgPrefs;
Preferences histPrefs;

String deviceId;
String deviceName;
String mdnsHost;
bool isAccessPoint = false;
bool dnsStarted = false;

uint32_t bootMs = 0;
uint32_t lastHelloMs = 0;
uint32_t lastWiFiCheckMs = 0;
uint32_t lastHistoryChangeMs = 0;
bool historyDirty = false;

uint32_t localWebId = 0;
uint32_t localNetworkId = 0;

uint32_t udpRxCount = 0;
uint32_t udpTxCount = 0;
uint32_t ackRxCount = 0;
uint32_t ackTxCount = 0;
uint32_t relayCount = 0;
uint32_t duplicateCount = 0;
uint32_t retryCount = 0;
uint32_t failureCount = 0;

struct ChatMessage {
  uint32_t webId;
  uint32_t msgId;
  uint32_t ms;
  String origin;
  String sender;
  String room;
  String text;
  String status;
  bool local;
};

struct PeerInfo {
  String id;
  String name;
  IPAddress ip;
  int32_t rssi;
  uint32_t lastSeenMs;
};

struct SeenKey {
  String origin;
  uint32_t msgId;
  uint32_t seenMs;
};

struct OutboxItem {
  bool active;
  uint32_t msgId;
  uint32_t createdMs;
  uint32_t lastSendMs;
  uint8_t attempts;
  String sender;
  String room;
  String text;
  String expectedIds[MAX_PEERS];
  bool acked[MAX_PEERS];
  uint8_t expectedCount;
  uint8_t ackedCount;
  String status;
};

ChatMessage messages[MAX_MESSAGES];
int messageStart = 0;
int messageCount = 0;

PeerInfo peers[MAX_PEERS];
int peerCount = 0;

SeenKey seen[MAX_SEEN];
int seenCount = 0;
int seenStart = 0;

OutboxItem outbox[MAX_OUTBOX];

String htmlEscape(const String &input);
String ipToString(IPAddress ip);
IPAddress localIP();

const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Field Chat</title>
<style>
:root{font-family:Arial,sans-serif;background:#eef3f5;color:#17211f}
body{margin:0}
header{background:#123f39;color:white;padding:12px 14px}
h1{font-size:19px;margin:0}
main{max-width:820px;margin:0 auto;padding:10px}
.panel{background:white;border:1px solid #d7e0e2;border-radius:8px;margin:9px 0;padding:11px}
.row{display:flex;gap:8px;align-items:center}
.row>*{min-width:0}
input,select,button{font-size:16px;border-radius:6px;border:1px solid #b9c5c7;padding:9px}
button{background:#17614e;color:white;border-color:#17614e;font-weight:700}
button.secondary{background:#eef3f5;color:#17211f;border-color:#b9c5c7}
button:disabled{background:#8aa19b;border-color:#8aa19b}
#messages{height:52vh;overflow:auto;background:#f8fbfb}
.msg{padding:8px 0;border-bottom:1px solid #e4ebec}
.mine .text{background:#e5f3ef}
.text{display:inline-block;max-width:100%;padding:7px 9px;border-radius:7px;background:#f1f5f5;white-space:pre-wrap;word-break:break-word}
.meta{font-size:12px;color:#5f6c6a;margin-bottom:3px}
.status{font-size:13px;color:#40504d;line-height:1.45}
.peers{font-size:13px;color:#40504d}
.pill{display:inline-block;background:#e3ece9;border:1px solid #cad8d5;border-radius:999px;padding:4px 8px;margin:3px}
#chatText{flex:1}
a{color:#17614e}
</style>
</head>
<body>
<header><h1>Offline Resilient Field Chat</h1></header>
<main>
  <section class="panel status">
    <div><strong>Device:</strong> <span id="device">...</span></div>
    <div><strong>Network:</strong> <span id="network">...</span></div>
    <div><strong>Address:</strong> <span id="address">...</span></div>
    <div><strong>Status:</strong> <span id="wsState">connecting</span> · <span id="clients">0</span> browser client(s) · <a href="/portal">nodes</a> · <a href="/admin">admin</a></div>
  </section>

  <section class="panel">
    <div class="row">
      <input id="name" maxlength="24" placeholder="Device nickname">
      <button id="saveName">Save</button>
      <select id="room">
        <option value="general">general</option>
        <option value="field">field</option>
        <option value="admin">admin</option>
      </select>
    </div>
  </section>

  <section class="panel peers">
    <strong>Peers</strong>
    <div id="peers">Searching...</div>
  </section>

  <section class="panel" id="messages"></section>

  <section class="panel">
    <div class="row">
      <input id="chatText" maxlength="220" placeholder="Type a message">
      <button id="send">Send</button>
    </div>
    <div style="margin-top:8px"><button class="secondary" id="clear">Clear local history</button></div>
  </section>
</main>
<script>
const $=id=>document.getElementById(id);
const messagesEl=$('messages');
let ws;
let state={deviceName:'',mode:'',ssid:'',ip:'',host:'',peers:[]};
let messages=[];
let room=localStorage.getItem('room')||'general';
$('room').value=room;
function esc(s){return String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
function clock(ms){const s=Math.floor(ms/1000);const m=Math.floor(s/60);return 'T+'+m+'m '+(s%60)+'s';}
function renderStatus(){
  $('device').textContent=state.deviceName||'...';
  $('name').value=$('name').value||state.deviceName||'';
  $('network').textContent=(state.mode||'')+' on '+(state.ssid||'');
  $('address').textContent=(state.ip||'')+' / '+(state.host||'')+'.local';
  $('clients').textContent=state.webSocketClients??0;
  $('peers').innerHTML=state.peers&&state.peers.length?state.peers.map(p=>`<span class="pill">${esc(p.name)} ${esc(p.ip)} ${p.rssi?esc(p.rssi+' dBm'):''}</span>`).join(' '):'No peers yet';
}
function renderMessages(){
  const atBottom=messagesEl.scrollTop+messagesEl.clientHeight+40>=messagesEl.scrollHeight;
  messagesEl.innerHTML='';
  messages.filter(m=>m.room===room).forEach(m=>{
    const div=document.createElement('div');
    div.className='msg '+(m.local?'mine':'');
    const st=m.local?` · ${esc(m.status||'sending')}`:'';
    div.innerHTML=`<div class="meta">${esc(m.sender)} · ${clock(m.ms)} · ${esc(m.room)}${st}</div><div class="text">${esc(m.text)}</div>`;
    messagesEl.appendChild(div);
  });
  if(atBottom)messagesEl.scrollTop=messagesEl.scrollHeight;
}
function applyMessage(m){
  const i=messages.findIndex(x=>x.webId===m.webId);
  if(i>=0)messages[i]=m; else messages.push(m);
  messages=messages.slice(-100);
  renderMessages();
}
function applyDelivery(d){
  const m=messages.find(x=>x.origin===d.origin&&x.msgId===d.msgId);
  if(m){m.status=d.status;renderMessages();}
}
function connect(){
  ws=new WebSocket(`ws://${location.hostname}:81/`);
  ws.onopen=()=>{$('wsState').textContent='live';ws.send(JSON.stringify({type:'hello'}));};
  ws.onclose=()=>{$('wsState').textContent='reconnecting';setTimeout(connect,1500);};
  ws.onerror=()=>{$('wsState').textContent='error';};
  ws.onmessage=e=>{
    const msg=JSON.parse(e.data);
    if(msg.type==='state'){state=msg;renderStatus();}
    if(msg.type==='history'){messages=msg.messages||[];renderMessages();}
    if(msg.type==='message')applyMessage(msg.message);
    if(msg.type==='delivery')applyDelivery(msg);
  };
}
async function post(path,body){
  await fetch(path,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body});
}
$('room').onchange=()=>{room=$('room').value;localStorage.setItem('room',room);renderMessages();};
$('saveName').onclick=async()=>{await post('/api/name','name='+encodeURIComponent($('name').value.trim()));};
$('send').onclick=async()=>{
  const text=$('chatText').value.trim();
  if(!text)return;
  $('send').disabled=true;
  try{await post('/api/send','room='+encodeURIComponent(room)+'&text='+encodeURIComponent(text));$('chatText').value='';}
  finally{$('send').disabled=false;$('chatText').focus();}
};
$('chatText').addEventListener('keydown',e=>{if(e.key==='Enter')$('send').click();});
$('clear').onclick=async()=>{if(confirm('Clear local message history on this ESP32?')){await post('/api/clear','');messages=[];renderMessages();}};
connect();
</script>
</body>
</html>
)HTML";

const char ADMIN_HTML[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Field Chat Admin</title>
<style>
body{font-family:Arial,sans-serif;background:#eef3f5;color:#17211f;margin:0}
main{max-width:900px;margin:0 auto;padding:14px}
.panel{background:white;border:1px solid #d7e0e2;border-radius:8px;margin:10px 0;padding:12px}
table{width:100%;border-collapse:collapse;font-size:14px}
td,th{border-bottom:1px solid #e4ebec;text-align:left;padding:7px}
a{color:#17614e}
</style>
</head>
<body><main>
<h1>Admin Diagnostics</h1>
<p><a href="/">Back to chat</a></p>
<section class="panel"><pre id="stats">Loading...</pre></section>
<section class="panel"><h2>Peers</h2><table id="peers"></table></section>
</main>
<script>
function esc(s){return String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
async function load(){
 const r=await fetch('/api/admin'); const s=await r.json();
 document.getElementById('stats').textContent=JSON.stringify(s,null,2);
 document.getElementById('peers').innerHTML='<tr><th>Name</th><th>ID</th><th>IP</th><th>RSSI</th><th>Last seen ms ago</th></tr>'+
  s.peers.map(p=>`<tr><td>${esc(p.name)}</td><td>${esc(p.id)}</td><td>${esc(p.ip)}</td><td>${p.rssi}</td><td>${p.ageMs}</td></tr>`).join('');
}
load(); setInterval(load,2000);
</script>
</body></html>
)HTML";

String portalHtml() {
  String html = F("<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
                  "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                  "<meta http-equiv=\"refresh\" content=\"4\">"
                  "<title>ESP Chat Nodes</title><style>"
                  "body{font-family:Arial,sans-serif;background:#eef3f5;color:#17211f;margin:0}"
                  "main{max-width:760px;margin:0 auto;padding:14px}"
                  ".node{display:block;background:white;border:1px solid #d7e0e2;border-radius:8px;margin:10px 0;padding:13px;text-decoration:none;color:#17211f}"
                  ".name{font-size:18px;font-weight:700}.meta{font-size:13px;color:#52605d;margin-top:5px}"
                  "a.admin{font-size:13px;color:#17614e}</style></head><body><main>"
                  "<h1>Choose ESP32 Chat Node</h1>"
                  "<p>This captive portal opens on the AP node first. Choose the ESP32 you want this browser to control.</p>");

  html += "<a class=\"node\" href=\"http://" + ipToString(localIP()) + "/\">";
  html += "<div class=\"name\">" + htmlEscape(deviceName) + " (this AP)</div>";
  html += "<div class=\"meta\">" + ipToString(localIP()) + " / " + htmlEscape(mdnsHost) + ".local</div>";
  html += "</a>";

  for (int i = 0; i < peerCount; i++) {
    html += "<a class=\"node\" href=\"http://" + ipToString(peers[i].ip) + "/\">";
    html += "<div class=\"name\">" + htmlEscape(peers[i].name) + "</div>";
    html += "<div class=\"meta\">" + ipToString(peers[i].ip) + " / RSSI " + String(peers[i].rssi) + " dBm";
    html += " / last seen " + String(millis() - peers[i].lastSeenMs) + " ms ago</div></a>";
  }

  if (peerCount == 0) {
    html += "<p>No client ESP32 nodes discovered yet. Keep this page open; it refreshes automatically.</p>";
  }

  html += "<p><a class=\"admin\" href=\"/admin\">Open AP admin diagnostics</a></p>";
  html += "</main></body></html>";
  return html;
}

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

String htmlEscape(const String &input) {
  String out;
  out.reserve(input.length() + 8);
  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '"') out += "&quot;";
    else if (c == '\'') out += "&#39;";
    else out += c;
  }
  return out;
}

String cleanField(String value, int maxLen) {
  value.trim();
  value.replace("|", "/");
  value.replace("\t", " ");
  value.replace("\r", " ");
  value.replace("\n", " ");
  if (value.length() > maxLen) {
    value = value.substring(0, maxLen);
  }
  return value;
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
  return IPAddress(ip[0] | ~subnet[0], ip[1] | ~subnet[1], ip[2] | ~subnet[2], ip[3] | ~subnet[3]);
}

String makeDeviceId() {
  uint64_t mac = ESP.getEfuseMac();
  char buf[13];
  snprintf(buf, sizeof(buf), "%04X%08X", (uint16_t)(mac >> 32), (uint32_t)mac);
  return String(buf);
}

String messageJson(const ChatMessage &m) {
  String json = "{";
  json += "\"webId\":" + String(m.webId) + ",";
  json += "\"msgId\":" + String(m.msgId) + ",";
  json += "\"ms\":" + String(m.ms) + ",";
  json += "\"origin\":\"" + jsonEscape(m.origin) + "\",";
  json += "\"sender\":\"" + jsonEscape(m.sender) + "\",";
  json += "\"room\":\"" + jsonEscape(m.room) + "\",";
  json += "\"text\":\"" + jsonEscape(m.text) + "\",";
  json += "\"status\":\"" + jsonEscape(m.status) + "\",";
  json += "\"local\":" + String(m.local ? "true" : "false");
  json += "}";
  return json;
}

String stateJson() {
  String json = "{";
  json += "\"type\":\"state\",";
  json += "\"deviceId\":\"" + jsonEscape(deviceId) + "\",";
  json += "\"deviceName\":\"" + jsonEscape(deviceName) + "\",";
  json += "\"mode\":\"" + String(isAccessPoint ? "Access Point" : "Client") + "\",";
  json += "\"ssid\":\"" + String(CHAT_SSID) + "\",";
  json += "\"ip\":\"" + ipToString(localIP()) + "\",";
  json += "\"host\":\"" + jsonEscape(mdnsHost) + "\",";
  json += "\"webSocketClients\":" + String(webSocket.connectedClients()) + ",";
  json += "\"peers\":[";
  for (int i = 0; i < peerCount; i++) {
    if (i) json += ",";
    json += "{\"id\":\"" + jsonEscape(peers[i].id) + "\",";
    json += "\"name\":\"" + jsonEscape(peers[i].name) + "\",";
    json += "\"ip\":\"" + ipToString(peers[i].ip) + "\",";
    json += "\"rssi\":" + String(peers[i].rssi) + "}";
  }
  json += "]}";
  return json;
}

String historyJson() {
  String json = "{\"type\":\"history\",\"messages\":[";
  for (int i = 0; i < messageCount; i++) {
    if (i) json += ",";
    int index = (messageStart + i) % MAX_MESSAGES;
    json += messageJson(messages[index]);
  }
  json += "]}";
  return json;
}

void pushState() {
  String json = stateJson();
  webSocket.broadcastTXT(json);
}

void pushMessage(const ChatMessage &m) {
  String json = "{\"type\":\"message\",\"message\":" + messageJson(m) + "}";
  webSocket.broadcastTXT(json);
}

void pushDelivery(const OutboxItem &item) {
  String json = "{\"type\":\"delivery\",\"origin\":\"" + jsonEscape(deviceId) + "\",";
  json += "\"msgId\":" + String(item.msgId) + ",";
  json += "\"status\":\"" + jsonEscape(item.status) + "\"}";
  webSocket.broadcastTXT(json);
}

void markHistoryDirty() {
  historyDirty = true;
  lastHistoryChangeMs = millis();
}

void addSeen(const String &origin, uint32_t msgId) {
  int index = (seenStart + seenCount) % MAX_SEEN;
  if (seenCount == MAX_SEEN) {
    index = seenStart;
    seenStart = (seenStart + 1) % MAX_SEEN;
  } else {
    seenCount++;
  }
  seen[index] = {origin, msgId, millis()};
}

bool hasSeen(const String &origin, uint32_t msgId) {
  for (int i = 0; i < seenCount; i++) {
    int index = (seenStart + i) % MAX_SEEN;
    if (seen[index].origin == origin && seen[index].msgId == msgId) {
      return true;
    }
  }
  return false;
}

ChatMessage *findMessage(const String &origin, uint32_t msgId) {
  for (int i = 0; i < messageCount; i++) {
    int index = (messageStart + i) % MAX_MESSAGES;
    if (messages[index].origin == origin && messages[index].msgId == msgId) {
      return &messages[index];
    }
  }
  return nullptr;
}

ChatMessage &storeMessage(const String &origin, uint32_t msgId, const String &sender, const String &room, const String &text, bool local, const String &status) {
  int index = (messageStart + messageCount) % MAX_MESSAGES;
  if (messageCount == MAX_MESSAGES) {
    index = messageStart;
    messageStart = (messageStart + 1) % MAX_MESSAGES;
  } else {
    messageCount++;
  }

  messages[index].webId = ++localWebId;
  messages[index].msgId = msgId;
  messages[index].ms = millis();
  messages[index].origin = origin;
  messages[index].sender = sender;
  messages[index].room = room;
  messages[index].text = text;
  messages[index].local = local;
  messages[index].status = status;
  markHistoryDirty();
  return messages[index];
}

void upsertPeer(const String &id, const String &name, IPAddress ip, int32_t rssi) {
  if (id == deviceId || id.length() == 0) return;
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
    Serial.printf("Peer discovered: %s %s\n", name.c_str(), ipToString(ip).c_str());
    pushState();
  }
}

void prunePeers() {
  bool changed = false;
  uint32_t now = millis();
  for (int i = 0; i < peerCount;) {
    if (now - peers[i].lastSeenMs > PEER_TIMEOUT_MS) {
      for (int j = i; j < peerCount - 1; j++) peers[j] = peers[j + 1];
      peerCount--;
      changed = true;
    } else {
      i++;
    }
  }
  if (changed) pushState();
}

void sendUdpLine(const String &line) {
  udp.beginPacket(broadcastIP(), UDP_PORT);
  udp.print(line);
  udp.endPacket();
  udpTxCount++;
}

void sendHello() {
  int32_t rssi = isAccessPoint ? 0 : WiFi.RSSI();
  sendUdpLine("HELLO|" + deviceId + "|" + cleanField(deviceName, MAX_NAME_LEN) + "|" + ipToString(localIP()) + "|" + String(rssi));
}

void sendAck(const String &origin, uint32_t msgId, uint8_t ttl = ACK_TTL) {
  sendUdpLine("ACK|" + deviceId + "|" + origin + "|" + String(msgId) + "|" + String(ttl));
  ackTxCount++;
}

void sendMessagePacket(const String &origin, uint32_t msgId, const String &sender, const String &room, const String &text, uint8_t ttl) {
  String line = "MSG|" + origin + "|" + String(msgId) + "|" + cleanField(sender, MAX_NAME_LEN) + "|";
  line += cleanField(room, MAX_ROOM_LEN) + "|" + String(millis()) + "|" + String(ttl) + "|" + cleanField(text, MAX_TEXT_LEN);
  sendUdpLine(line);
}

OutboxItem *findOutbox(uint32_t msgId) {
  for (int i = 0; i < MAX_OUTBOX; i++) {
    if (outbox[i].active && outbox[i].msgId == msgId) return &outbox[i];
  }
  return nullptr;
}

void updateOutboxStatus(OutboxItem &item) {
  String next;
  if (item.expectedCount == 0) next = "sent";
  else if (item.ackedCount == item.expectedCount) next = "delivered";
  else if (item.attempts > MAX_RETRIES) next = item.ackedCount > 0 ? "partial" : "failed";
  else next = item.ackedCount > 0 ? "partial" : "sending";

  if (next != item.status) {
    item.status = next;
    ChatMessage *m = findMessage(deviceId, item.msgId);
    if (m) {
      m->status = next;
      markHistoryDirty();
      pushMessage(*m);
    }
    pushDelivery(item);
  }
}

void trackOutbound(uint32_t msgId, const String &sender, const String &room, const String &text) {
  int slot = -1;
  for (int i = 0; i < MAX_OUTBOX; i++) {
    if (!outbox[i].active) {
      slot = i;
      break;
    }
  }
  if (slot < 0) slot = 0;

  outbox[slot] = {};
  outbox[slot].active = true;
  outbox[slot].msgId = msgId;
  outbox[slot].createdMs = millis();
  outbox[slot].lastSendMs = millis();
  outbox[slot].attempts = 0;
  outbox[slot].sender = sender;
  outbox[slot].room = room;
  outbox[slot].text = text;
  outbox[slot].status = "sending";
  outbox[slot].expectedCount = min(peerCount, MAX_PEERS);
  for (int i = 0; i < outbox[slot].expectedCount; i++) {
    outbox[slot].expectedIds[i] = peers[i].id;
    outbox[slot].acked[i] = false;
  }
}

void processRetries() {
  uint32_t now = millis();
  for (int i = 0; i < MAX_OUTBOX; i++) {
    if (!outbox[i].active) continue;
    OutboxItem &item = outbox[i];
    updateOutboxStatus(item);
    if (item.status == "delivered" || item.status == "failed" || item.status == "partial") continue;
    if (now - item.lastSendMs >= RETRY_INTERVAL_MS) {
      item.lastSendMs = now;
      item.attempts++;
      if (item.attempts > MAX_RETRIES) {
        failureCount++;
        Serial.printf("Delivery failed/partial for msg %lu\n", (unsigned long)item.msgId);
        updateOutboxStatus(item);
      } else {
        retryCount++;
        Serial.printf("Retry %u for msg %lu\n", item.attempts, (unsigned long)item.msgId);
        sendMessagePacket(deviceId, item.msgId, item.sender, item.room, item.text, DEFAULT_TTL);
      }
    }
  }
}

void handleAck(const String &from, const String &origin, uint32_t msgId, uint8_t ttl) {
  ackRxCount++;
  if (origin == deviceId) {
    OutboxItem *item = findOutbox(msgId);
    if (!item) return;
    for (int i = 0; i < item->expectedCount; i++) {
      if (item->expectedIds[i] == from && !item->acked[i]) {
        item->acked[i] = true;
        item->ackedCount++;
        Serial.printf("ACK from %s for msg %lu\n", from.c_str(), (unsigned long)msgId);
        updateOutboxStatus(*item);
        return;
      }
    }
  } else if (ttl > 0) {
    sendUdpLine("ACK|" + from + "|" + origin + "|" + String(msgId) + "|" + String(ttl - 1));
    relayCount++;
  }
}

void handleIncomingMessage(const String &origin, uint32_t msgId, const String &sender, const String &room, uint8_t ttl, const String &text) {
  if (origin == deviceId) return;
  if (hasSeen(origin, msgId)) {
    duplicateCount++;
    return;
  }
  addSeen(origin, msgId);
  ChatMessage &m = storeMessage(origin, msgId, sender, room, text, false, "");
  pushMessage(m);
  sendAck(origin, msgId);
  Serial.printf("RX chat from %s room=%s: %s\n", sender.c_str(), room.c_str(), text.c_str());
  if (ttl > 0) {
    sendMessagePacket(origin, msgId, sender, room, text, ttl - 1);
    relayCount++;
    Serial.printf("Relayed msg %lu ttl=%u\n", (unsigned long)msgId, ttl - 1);
  }
}

int splitPacket(const String &line, String parts[], int maxParts) {
  int count = 0;
  int start = 0;
  while (count < maxParts - 1) {
    int pos = line.indexOf('|', start);
    if (pos < 0) break;
    parts[count++] = line.substring(start, pos);
    start = pos + 1;
  }
  parts[count++] = line.substring(start);
  return count;
}

void processUdp() {
  int packetSize = udp.parsePacket();
  if (!packetSize) return;
  udpRxCount++;

  String line;
  line.reserve(min(packetSize, 360));
  while (udp.available() && line.length() < 360) {
    char c = (char)udp.read();
    if (c >= 32 || c == '\n' || c == '\r') line += c;
  }
  line.trim();
  if (line.length() < 3) return;

  String parts[8];
  int n = splitPacket(line, parts, 8);
  if (parts[0] == "HELLO" && n >= 5) {
    IPAddress ip;
    ip.fromString(parts[3]);
    upsertPeer(parts[1], cleanField(parts[2], MAX_NAME_LEN), ip, parts[4].toInt());
  } else if (parts[0] == "MSG" && n >= 8) {
    handleIncomingMessage(parts[1], parts[2].toInt(), cleanField(parts[3], MAX_NAME_LEN), cleanField(parts[4], MAX_ROOM_LEN), parts[6].toInt(), cleanField(parts[7], MAX_TEXT_LEN));
  } else if (parts[0] == "ACK" && n >= 5) {
    handleAck(parts[1], parts[2], parts[3].toInt(), parts[4].toInt());
  }
}

void saveHistoryNow() {
  histPrefs.begin("hist", false);
  histPrefs.clear();
  histPrefs.putUInt("count", messageCount);
  for (int i = 0; i < messageCount; i++) {
    int index = (messageStart + i) % MAX_MESSAGES;
    ChatMessage &m = messages[index];
    String row = m.origin + "\t" + String(m.msgId) + "\t" + String(m.ms) + "\t";
    row += cleanField(m.sender, MAX_NAME_LEN) + "\t" + cleanField(m.room, MAX_ROOM_LEN) + "\t";
    row += cleanField(m.text, MAX_TEXT_LEN) + "\t" + String(m.local ? "1" : "0") + "\t" + cleanField(m.status, 16);
    histPrefs.putString(("m" + String(i)).c_str(), row);
  }
  histPrefs.end();
  historyDirty = false;
  Serial.println("History saved.");
}

void maybeSaveHistory() {
  if (historyDirty && millis() - lastHistoryChangeMs > HISTORY_SAVE_DELAY_MS) {
    saveHistoryNow();
  }
}

void loadHistory() {
  histPrefs.begin("hist", true);
  int count = min((int)histPrefs.getUInt("count", 0), MAX_MESSAGES);
  for (int i = 0; i < count; i++) {
    String row = histPrefs.getString(("m" + String(i)).c_str(), "");
    String parts[8];
    if (splitPacket(row, parts, 8) < 8) continue;
  }
  // History rows are tab-delimited, parsed below to keep UDP parsing simple.
  for (int i = 0; i < count; i++) {
    String row = histPrefs.getString(("m" + String(i)).c_str(), "");
    int p1 = row.indexOf('\t');
    int p2 = row.indexOf('\t', p1 + 1);
    int p3 = row.indexOf('\t', p2 + 1);
    int p4 = row.indexOf('\t', p3 + 1);
    int p5 = row.indexOf('\t', p4 + 1);
    int p6 = row.indexOf('\t', p5 + 1);
    int p7 = row.indexOf('\t', p6 + 1);
    if (p1 < 0 || p2 < 0 || p3 < 0 || p4 < 0 || p5 < 0 || p6 < 0 || p7 < 0) continue;
    ChatMessage &m = storeMessage(row.substring(0, p1), row.substring(p1 + 1, p2).toInt(), row.substring(p3 + 1, p4), row.substring(p4 + 1, p5), row.substring(p5 + 1, p6), row.substring(p6 + 1, p7) == "1", row.substring(p7 + 1));
    m.ms = row.substring(p2 + 1, p3).toInt();
    addSeen(m.origin, m.msgId);
  }
  histPrefs.end();
  historyDirty = false;
  Serial.printf("Loaded %d history messages.\n", messageCount);
}

void clearHistory() {
  messageStart = 0;
  messageCount = 0;
  localWebId = 0;
  histPrefs.begin("hist", false);
  histPrefs.clear();
  histPrefs.end();
  historyDirty = false;
  String json = historyJson();
  webSocket.broadcastTXT(json);
  Serial.println("History cleared.");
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
    Serial.print("Joined AP. IP: ");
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
  dnsServer.start(DNS_PORT, "*", WiFi.softAPIP());
  dnsStarted = true;
  Serial.print("Created AP. IP: ");
  Serial.println(WiFi.softAPIP());
}

void setupWiFi() {
  WiFi.persistent(false);
  WiFi.setSleep(false);
  WiFi.mode(WIFI_STA);
  delay(200);
  if (!connectToExistingNetwork()) startAccessPoint();
}

void setupMDNS() {
  mdnsHost = "esp-chat-" + deviceId.substring(deviceId.length() - 4);
  mdnsHost.toLowerCase();
  if (MDNS.begin(mdnsHost.c_str())) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    MDNS.addService("ws", "tcp", WS_PORT);
    Serial.printf("mDNS: http://%s.local\n", mdnsHost.c_str());
  } else {
    Serial.println("mDNS start failed.");
  }
}

String adminJson() {
  uint32_t now = millis();
  String json = "{";
  json += "\"nodeId\":\"" + jsonEscape(deviceId) + "\",";
  json += "\"deviceNickname\":\"" + jsonEscape(deviceName) + "\",";
  json += "\"wifiMode\":\"" + String(isAccessPoint ? "AP" : "Client") + "\",";
  json += "\"ssid\":\"" + String(CHAT_SSID) + "\",";
  json += "\"ip\":\"" + ipToString(localIP()) + "\",";
  json += "\"mdns\":\"" + jsonEscape(mdnsHost) + ".local\",";
  json += "\"uptimeMs\":" + String(now - bootMs) + ",";
  json += "\"freeHeap\":" + String(ESP.getFreeHeap()) + ",";
  json += "\"peerCount\":" + String(peerCount) + ",";
  json += "\"messageCount\":" + String(messageCount) + ",";
  json += "\"duplicatePacketCount\":" + String(duplicateCount) + ",";
  json += "\"udpReceived\":" + String(udpRxCount) + ",";
  json += "\"udpSent\":" + String(udpTxCount) + ",";
  json += "\"ackReceived\":" + String(ackRxCount) + ",";
  json += "\"ackSent\":" + String(ackTxCount) + ",";
  json += "\"relayCount\":" + String(relayCount) + ",";
  json += "\"retryCount\":" + String(retryCount) + ",";
  json += "\"failureCount\":" + String(failureCount) + ",";
  json += "\"webSocketClients\":" + String(webSocket.connectedClients()) + ",";
  json += "\"peers\":[";
  for (int i = 0; i < peerCount; i++) {
    if (i) json += ",";
    json += "{\"id\":\"" + jsonEscape(peers[i].id) + "\",";
    json += "\"name\":\"" + jsonEscape(peers[i].name) + "\",";
    json += "\"ip\":\"" + ipToString(peers[i].ip) + "\",";
    json += "\"rssi\":" + String(peers[i].rssi) + ",";
    json += "\"ageMs\":" + String(now - peers[i].lastSeenMs) + "}";
  }
  json += "]}";
  return json;
}

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handlePortal() {
  server.send(200, "text/html", portalHtml());
}

void handleAdminPage() {
  server.send_P(200, "text/html", ADMIN_HTML);
}

void handleStatus() {
  server.send(200, "application/json", stateJson());
}

void handleMessages() {
  server.send(200, "application/json", historyJson());
}

void handleAdminApi() {
  server.send(200, "application/json", adminJson());
}

void handleSetName() {
  if (!server.hasArg("name")) {
    server.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  deviceName = cleanField(server.arg("name"), MAX_NAME_LEN);
  if (deviceName.length() == 0) deviceName = "ESP-" + deviceId.substring(deviceId.length() - 4);
  cfgPrefs.begin("cfg", false);
  cfgPrefs.putString("name", deviceName);
  cfgPrefs.end();
  sendHello();
  pushState();
  Serial.printf("Device renamed: %s\n", deviceName.c_str());
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleSend() {
  if (!server.hasArg("text")) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"missing text\"}");
    return;
  }
  String room = server.hasArg("room") ? cleanField(server.arg("room"), MAX_ROOM_LEN) : "general";
  String text = cleanField(server.arg("text"), MAX_TEXT_LEN);
  if (room.length() == 0) room = "general";
  if (text.length() == 0) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"empty text\"}");
    return;
  }

  uint32_t msgId = ++localNetworkId;
  addSeen(deviceId, msgId);
  ChatMessage &m = storeMessage(deviceId, msgId, deviceName, room, text, true, peerCount ? "sending" : "sent");
  trackOutbound(msgId, deviceName, room, text);
  sendMessagePacket(deviceId, msgId, deviceName, room, text, DEFAULT_TTL);
  pushMessage(m);
  Serial.printf("TX chat room=%s: %s\n", room.c_str(), text.c_str());
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleClear() {
  clearHistory();
  server.send(200, "application/json", "{\"ok\":true}");
}

void redirectCaptive() {
  server.sendHeader("Location", String("http://") + ipToString(localIP()) + "/portal", true);
  server.send(302, "text/plain", "");
}

void handleNotFound() {
  if (isAccessPoint) {
    redirectCaptive();
  } else {
    server.send(404, "text/plain", "Not found");
  }
}

void webSocketEvent(uint8_t num, WStype_t type, uint8_t *payload, size_t length) {
  if (type == WStype_CONNECTED) {
    IPAddress ip = webSocket.remoteIP(num);
    Serial.printf("WebSocket client %u connected from %s\n", num, ipToString(ip).c_str());
    String state = stateJson();
    String history = historyJson();
    webSocket.sendTXT(num, state);
    webSocket.sendTXT(num, history);
  } else if (type == WStype_DISCONNECTED) {
    Serial.printf("WebSocket client %u disconnected\n", num);
  } else if (type == WStype_TEXT) {
    (void)payload;
    (void)length;
    String state = stateJson();
    webSocket.sendTXT(num, state);
  }
}

void setupWeb() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/portal", HTTP_GET, handlePortal);
  server.on("/admin", HTTP_GET, handleAdminPage);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/messages", HTTP_GET, handleMessages);
  server.on("/api/admin", HTTP_GET, handleAdminApi);
  server.on("/api/name", HTTP_POST, handleSetName);
  server.on("/api/send", HTTP_POST, handleSend);
  server.on("/api/clear", HTTP_POST, handleClear);
  server.on("/generate_204", HTTP_GET, redirectCaptive);
  server.on("/hotspot-detect.html", HTTP_GET, redirectCaptive);
  server.on("/connecttest.txt", HTTP_GET, redirectCaptive);
  server.on("/ncsi.txt", HTTP_GET, redirectCaptive);
  server.onNotFound(handleNotFound);
  server.begin();

  webSocket.begin();
  webSocket.onEvent(webSocketEvent);
  Serial.println("HTTP and WebSocket servers started.");
}

void setup() {
  Serial.begin(115200);
  delay(500);
  bootMs = millis();
  Serial.println();
  Serial.println("Offline Resilient Field Chat starting...");

  deviceId = makeDeviceId();
  cfgPrefs.begin("cfg", true);
  deviceName = cfgPrefs.getString("name", "");
  cfgPrefs.end();
  if (deviceName.length() == 0) deviceName = "ESP-" + deviceId.substring(deviceId.length() - 4);

  setupWiFi();
  setupMDNS();
  udp.begin(UDP_PORT);
  loadHistory();
  setupWeb();

  if (messageCount == 0) {
    ChatMessage &m = storeMessage(deviceId, ++localNetworkId, "System", "general", "Node started: " + deviceName, true, "local");
    pushMessage(m);
  }
  sendHello();
}

void loop() {
  if (dnsStarted) dnsServer.processNextRequest();
  server.handleClient();
  webSocket.loop();
  processUdp();
  processRetries();
  prunePeers();
  maybeSaveHistory();

  uint32_t now = millis();
  if (now - lastHelloMs > HELLO_INTERVAL_MS) {
    lastHelloMs = now;
    sendHello();
    pushState();
  }

  if (!isAccessPoint && now - lastWiFiCheckMs > WIFI_RECHECK_MS) {
    lastWiFiCheckMs = now;
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("Wi-Fi lost. Reconnecting...");
      setupWiFi();
      setupMDNS();
      pushState();
    }
  }
}
