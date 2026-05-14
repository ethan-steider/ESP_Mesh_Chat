#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include "painlessMesh.h"

// Offline Resilient Field Chat - decentralized mesh edition.
// ESP-to-ESP routing is handled by painlessMesh. Each ESP32 also exposes
// a local captive-portal chat UI for nearby phones/laptops.

static const char *MESH_PREFIX = "ESP-Mesh-Chat";
static const char *MESH_PASSWORD = "espchat123";
static const uint16_t MESH_PORT = 5555;
static const uint8_t MESH_CHANNEL = 6;

static const uint16_t HTTP_PORT = 80;
static const uint16_t WS_PORT = 81;
static const uint16_t DNS_PORT = 53;

static const char *ADMIN_PASSWORD = "admin123";

static const uint32_t PRESENCE_INTERVAL_MS = 3000;
static const uint32_t HISTORY_SAVE_DELAY_MS = 2500;
static const uint32_t USER_TIMEOUT_MS = 20000;
static const uint32_t MESSAGE_TTL = 8;

static const int MAX_LOCAL_USERS = 8;
static const int MAX_REMOTE_USERS = 48;
static const int MAX_MESSAGES = 120;
static const int MAX_SEEN = 180;
static const int MAX_TEXT_LEN = 260;
static const int MAX_NAME_LEN = 24;
static const int MAX_ROOM_LEN = 16;

Scheduler meshScheduler;
painlessMesh mesh;
WebServer server(HTTP_PORT);
WebSocketsServer webSocket(WS_PORT);
DNSServer dnsServer;
Preferences prefs;

uint32_t nodeId = 0;
String nodeName;
String mdnsHost;
uint32_t bootMs = 0;
uint32_t lastPresenceMs = 0;
uint32_t lastHistoryChangeMs = 0;
bool historyDirty = false;

uint32_t localMsgCounter = 0;
uint32_t localWebCounter = 0;

uint32_t meshRxCount = 0;
uint32_t meshTxCount = 0;
uint32_t duplicateCount = 0;
uint32_t receiptRxCount = 0;
uint32_t receiptTxCount = 0;

struct LocalUser {
  bool active;
  uint8_t wsId;
  String sessionId;
  String nick;
  String room;
  bool admin;
  uint32_t lastSeenMs;
};

struct RemoteUser {
  bool active;
  String sessionId;
  String nick;
  String node;
  String room;
  bool admin;
  uint32_t lastSeenMs;
};

struct ChatMessage {
  uint32_t webId;
  String id;
  String originNode;
  String fromSession;
  String toSession;
  String sender;
  String room;
  String text;
  String kind;
  String status;
  uint64_t meshTimeUs;
  bool local;
};

struct SeenKey {
  String id;
  uint32_t seenMs;
};

LocalUser localUsers[MAX_LOCAL_USERS];
RemoteUser remoteUsers[MAX_REMOTE_USERS];
ChatMessage messages[MAX_MESSAGES];
SeenKey seen[MAX_SEEN];
int messageStart = 0;
int messageCount = 0;
int seenStart = 0;
int seenCount = 0;

String htmlEscape(const String &input);
String jsonEscape(const String &input);
String stateJson();
String historyJson();
void pushState();
void pushMessage(const ChatMessage &m);
void sendPresence();
void handleMeshMessage(uint32_t from, String &msg);

const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Mesh Field Chat</title>
<style>
:root{color-scheme:dark;--bg:#0d1117;--panel:#151b23;--panel2:#1b2430;--line:#303a46;--text:#e6edf3;--muted:#8b949e;--accent:#2dd4bf;--warn:#ff5d5d;--dm:#8b5cf6}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font-family:Inter,Arial,sans-serif}
.app{display:grid;grid-template-columns:260px 1fr;height:100vh}
aside{background:#101720;border-right:1px solid var(--line);padding:14px;overflow:auto}
main{display:flex;flex-direction:column;min-width:0}
h1{font-size:18px;margin:0 0 12px}.section{margin:14px 0}.label{font-size:11px;color:var(--muted);text-transform:uppercase;letter-spacing:.08em;margin-bottom:7px}
.pill,.chan,.user{display:flex;align-items:center;justify-content:space-between;gap:8px;width:100%;border:1px solid var(--line);background:var(--panel);color:var(--text);border-radius:9px;padding:9px 10px;margin:6px 0;text-decoration:none}
.chan.active{border-color:var(--accent);box-shadow:0 0 0 1px rgba(45,212,191,.2)}.badge{background:var(--warn);color:white;border-radius:999px;font-size:11px;padding:2px 7px}.dot{width:8px;height:8px;background:#3fb950;border-radius:50%;display:inline-block;margin-right:7px}
header{height:56px;border-bottom:1px solid var(--line);display:flex;align-items:center;justify-content:space-between;padding:0 16px;background:rgba(21,27,35,.9);backdrop-filter:blur(8px)}
#messages{flex:1;overflow:auto;padding:16px}.msg{display:flex;margin:10px 0;animation:fade .18s ease-out}.bubble{max-width:760px;background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:10px 12px}.msg.mine{justify-content:flex-end}.mine .bubble{background:#123c38;border-color:#1b6b61}.emergency .bubble{background:#3b1218;border-color:#b4232f}.dm .bubble{background:#24163f;border-color:#5b38b6}
.meta{font-size:12px;color:var(--muted);margin-bottom:4px}.text{white-space:pre-wrap;word-break:break-word;line-height:1.35}.composer{display:flex;gap:8px;padding:12px;border-top:1px solid var(--line);background:#101720}
input,select,button{border-radius:10px;border:1px solid var(--line);background:var(--panel2);color:var(--text);font-size:15px;padding:10px}input{flex:1}button{background:var(--accent);color:#06110f;border-color:var(--accent);font-weight:800}.ghost{background:var(--panel2);color:var(--text);border-color:var(--line)}
.modal{position:fixed;inset:0;background:rgba(0,0,0,.72);display:flex;align-items:center;justify-content:center;padding:18px}.box{width:min(420px,100%);background:var(--panel);border:1px solid var(--line);border-radius:16px;padding:18px}.hidden{display:none}
@keyframes fade{from{opacity:0;transform:translateY(4px)}to{opacity:1;transform:translateY(0)}}@media(max-width:760px){.app{grid-template-columns:1fr}aside{height:auto;max-height:42vh}.sidebarHidden aside{display:none}header button{display:inline-block}}
</style>
</head>
<body>
<div class="app" id="app">
<aside>
  <h1>Mesh Field Chat</h1>
  <div class="section"><div class="label">Session</div><div class="pill"><span id="me">Not signed in</span><span id="ws">...</span></div></div>
  <div class="section"><div class="label">Channels</div>
    <button class="chan active" data-room="general"># general</button>
    <button class="chan" data-room="emergency">! emergency <span id="emBadge"></span></button>
    <button class="chan" data-room="admin"># admin</button>
  </div>
  <div class="section"><div class="label">Direct Messages</div><div id="dmList"></div></div>
  <div class="section"><div class="label">Connected Users</div><div id="users"></div></div>
  <div class="section"><div class="label">Mesh Node Status</div><div id="mesh"></div><a class="pill" href="/admin">Admin diagnostics</a></div>
</aside>
<main>
  <header><button class="ghost" onclick="toggleSide()">Menu</button><strong id="roomTitle"># general</strong><span id="status">connecting</span></header>
  <section id="messages"></section>
  <section class="composer">
    <input id="text" maxlength="260" placeholder="Message">
    <button id="send">Send</button>
  </section>
</main>
</div>
<div class="modal hidden" id="login"><div class="box">
  <h2>Join offline mesh chat</h2>
  <p>Pick a nickname for this browser session.</p>
  <input id="nick" maxlength="24" placeholder="Nickname">
  <p><input id="adminPass" type="password" placeholder="Admin password, optional"></p>
  <button id="join">Join</button>
</div></div>
<script>
const $=id=>document.getElementById(id);let ws,me=localStorage.meshNick||'',admin=false,room=localStorage.meshRoom||'general',dmTarget='',messages=[],users=[],state={},readSent={};
function esc(s){return String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
function sid(){let s=localStorage.meshSession;if(!s){s='u'+Math.random().toString(16).slice(2)+Date.now().toString(16);localStorage.meshSession=s;}return s}
function title(){return dmTarget?'DM '+(users.find(u=>u.sessionId===dmTarget)?.nick||dmTarget.slice(0,6)):room==='emergency'?'! emergency':'# '+room}
function showLogin(){if(me){$('nick').value=me;$('login').classList.add('hidden')}else $('login').classList.remove('hidden')}
function connect(){ws=new WebSocket(`ws://${location.hostname}:81/`);ws.onopen=()=>{$('ws').textContent='live';$('status').textContent='live';if(me)hello()};ws.onclose=()=>{$('ws').textContent='offline';$('status').textContent='reconnecting';setTimeout(connect,1200)};ws.onmessage=e=>handle(JSON.parse(e.data))}
function hello(){ws.send(JSON.stringify({type:'hello',sessionId:sid(),nick:me,room,admin,adminPass:$('adminPass').value||''}));$('me').textContent=me+(admin?' (admin)':'');$('login').classList.add('hidden')}
function handle(m){if(m.type==='state'){state=m;users=m.users||[];renderSide()} if(m.type==='history'){messages=m.messages||[];renderMsgs()} if(m.type==='message'){upsert(m.message); if(m.message.kind==='emergency'&&room!=='emergency')$('emBadge').textContent='new'} if(m.type==='receipt'){let x=messages.find(v=>v.id===m.id);if(x){x.status=m.kind;renderMsgs()}}}
function upsert(m){let i=messages.findIndex(x=>x.id===m.id);if(i>=0)messages[i]=m;else messages.push(m);messages=messages.slice(-120);renderMsgs()}
function visible(m){if(dmTarget)return m.kind==='dm'&&(m.fromSession===dmTarget||m.toSession===dmTarget||(m.fromSession===sid()&&m.toSession===dmTarget));return m.room===room&&m.kind!=='dm'}
function renderMsgs(){let at=$('messages').scrollTop+$('messages').clientHeight+60>=$('messages').scrollHeight;let shown=messages.filter(visible);$('messages').innerHTML=shown.map(m=>{let mine=m.fromSession===sid();let st=mine?` · ${esc(m.status||'')}`:'';return `<div class="msg ${mine?'mine':''} ${m.kind==='emergency'?'emergency':''} ${m.kind==='dm'?'dm':''}"><div class="bubble"><div class="meta">${esc(m.sender)} · ${esc(m.time||'mesh time')}${st}</div><div class="text">${esc(m.text)}</div></div></div>`}).join('');shown.forEach(m=>{if(m.fromSession!==sid()&&!readSent[m.id]&&ws&&ws.readyState===1){readSent[m.id]=1;ws.send(JSON.stringify({type:'read',id:m.id}))}});if(at)$('messages').scrollTop=$('messages').scrollHeight}
function renderSide(){let nodes=(state.nodes||[]).length;$('mesh').innerHTML=`<div class="pill">Node ${esc(state.nodeName||'')}</div><div class="pill">${nodes} mesh peer(s)</div><div class="pill">${state.clients||0} browser client(s)</div>`;$('users').innerHTML=users.map(u=>`<button class="user" onclick="dm('${u.sessionId}')"><span><span class="dot"></span>${esc(u.nick)}</span><small>${esc(u.nodeName||'')}</small></button>`).join('')||'<div class="pill">No users</div>';$('dmList').innerHTML=users.filter(u=>u.sessionId!==sid()).slice(0,8).map(u=>`<button class="chan" onclick="dm('${u.sessionId}')">@ ${esc(u.nick)}</button>`).join('')}
function send(){let text=$('text').value.trim();if(!text)return;if(room==='admin'&&!admin){alert('Admin password required');return}ws.send(JSON.stringify({type:'send',sessionId:sid(),room,to:dmTarget,text,kind:dmTarget?'dm':room==='emergency'?'emergency':room==='admin'?'admin':'chat'}));$('text').value=''}
function dm(id){dmTarget=id;document.querySelectorAll('.chan').forEach(b=>b.classList.remove('active'));$('roomTitle').textContent=title();renderMsgs()}
function toggleSide(){$('app').classList.toggle('sidebarHidden')}
document.querySelectorAll('.chan[data-room]').forEach(b=>b.onclick=()=>{dmTarget='';room=b.dataset.room;localStorage.meshRoom=room;document.querySelectorAll('.chan').forEach(x=>x.classList.remove('active'));b.classList.add('active');$('roomTitle').textContent=title();if(room==='emergency')$('emBadge').textContent='';renderMsgs();if(ws&&ws.readyState===1)hello()});
$('send').onclick=send;$('text').onkeydown=e=>{if(e.key==='Enter')send()};$('join').onclick=()=>{me=$('nick').value.trim()||'Guest';admin=($('adminPass').value==='admin123');localStorage.meshNick=me;hello()};showLogin();connect();
document.querySelectorAll('.chan[data-room]').forEach(b=>{b.classList.toggle('active',b.dataset.room===room)});$('roomTitle').textContent=title();
</script>
</body></html>
)HTML";

const char ADMIN_HTML[] PROGMEM = R"HTML(
<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1"><title>Mesh Admin</title>
<style>body{font-family:Arial;background:#0d1117;color:#e6edf3;margin:0}main{max-width:900px;margin:0 auto;padding:16px}pre{background:#151b23;border:1px solid #303a46;border-radius:12px;padding:14px;white-space:pre-wrap}a{color:#2dd4bf}</style></head>
<body><main><h1>Mesh Admin</h1><p><a href="/">Back to chat</a></p><pre id="out">Loading...</pre><script>async function load(){out.textContent=JSON.stringify(await(await fetch('/api/admin')).json(),null,2)}load();setInterval(load,2000)</script></main></body></html>
)HTML";

String jsonEscape(const String &input) {
  String out;
  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c == '\\' || c == '"') out += '\\', out += c;
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if ((uint8_t)c < 32) out += ' ';
    else out += c;
  }
  return out;
}

String htmlEscape(const String &input) {
  String out;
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

String clean(String value, int maxLen) {
  value.trim();
  value.replace("|", "/");
  value.replace("\r", " ");
  value.replace("\n", " ");
  if (value.length() > maxLen) value = value.substring(0, maxLen);
  return value;
}

String makeSessionFallback(uint8_t wsId) {
  return "local-" + String(nodeId, HEX) + "-" + String(wsId);
}

String msgId() {
  localMsgCounter++;
  return String(nodeId, HEX) + "-" + String(localMsgCounter);
}

String meshTimeText(uint64_t meshUs) {
  uint64_t sec = meshUs / 1000000ULL;
  uint32_t h = (sec / 3600) % 24;
  uint32_t m = (sec / 60) % 60;
  uint32_t s = sec % 60;
  char buf[16];
  snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", (unsigned long)h, (unsigned long)m, (unsigned long)s);
  return String(buf);
}

bool hasSeen(const String &id) {
  for (int i = 0; i < seenCount; i++) {
    int idx = (seenStart + i) % MAX_SEEN;
    if (seen[idx].id == id) return true;
  }
  return false;
}

void addSeen(const String &id) {
  int idx = (seenStart + seenCount) % MAX_SEEN;
  if (seenCount == MAX_SEEN) {
    idx = seenStart;
    seenStart = (seenStart + 1) % MAX_SEEN;
  } else {
    seenCount++;
  }
  seen[idx] = {id, millis()};
}

ChatMessage &storeMessage(const String &id, const String &origin, const String &fromSession, const String &toSession, const String &sender, const String &room, const String &text, const String &kind, bool local, const String &status, uint64_t meshUs) {
  int idx = (messageStart + messageCount) % MAX_MESSAGES;
  if (messageCount == MAX_MESSAGES) {
    idx = messageStart;
    messageStart = (messageStart + 1) % MAX_MESSAGES;
  } else {
    messageCount++;
  }
  messages[idx] = {++localWebCounter, id, origin, fromSession, toSession, sender, room, text, kind, status, meshUs, local};
  historyDirty = true;
  lastHistoryChangeMs = millis();
  return messages[idx];
}

ChatMessage *findMessage(const String &id) {
  for (int i = 0; i < messageCount; i++) {
    int idx = (messageStart + i) % MAX_MESSAGES;
    if (messages[idx].id == id) return &messages[idx];
  }
  return nullptr;
}

LocalUser *findLocalByWs(uint8_t wsId) {
  for (int i = 0; i < MAX_LOCAL_USERS; i++) if (localUsers[i].active && localUsers[i].wsId == wsId) return &localUsers[i];
  return nullptr;
}

LocalUser *findLocalBySession(const String &sid) {
  for (int i = 0; i < MAX_LOCAL_USERS; i++) if (localUsers[i].active && localUsers[i].sessionId == sid) return &localUsers[i];
  return nullptr;
}

LocalUser *upsertLocalUser(uint8_t wsId, const String &sessionId, const String &nick, const String &room, bool admin) {
  LocalUser *u = findLocalByWs(wsId);
  if (!u) {
    for (int i = 0; i < MAX_LOCAL_USERS; i++) if (!localUsers[i].active) {
      u = &localUsers[i];
      u->active = true;
      u->wsId = wsId;
      break;
    }
  }
  if (!u) return nullptr;
  u->sessionId = sessionId.length() ? sessionId : makeSessionFallback(wsId);
  u->nick = clean(nick.length() ? nick : "Guest", MAX_NAME_LEN);
  u->room = clean(room.length() ? room : "general", MAX_ROOM_LEN);
  u->admin = admin;
  u->lastSeenMs = millis();
  return u;
}

void upsertRemoteUser(const String &sessionId, const String &nick, const String &node, const String &room, bool admin) {
  if (findLocalBySession(sessionId)) return;
  for (int i = 0; i < MAX_REMOTE_USERS; i++) {
    if (remoteUsers[i].active && remoteUsers[i].sessionId == sessionId) {
      remoteUsers[i].nick = nick;
      remoteUsers[i].node = node;
      remoteUsers[i].room = room;
      remoteUsers[i].admin = admin;
      remoteUsers[i].lastSeenMs = millis();
      return;
    }
  }
  for (int i = 0; i < MAX_REMOTE_USERS; i++) {
    if (!remoteUsers[i].active) {
      remoteUsers[i] = {true, sessionId, nick, node, room, admin, millis()};
      return;
    }
  }
}

String messageJson(const ChatMessage &m) {
  String json = "{";
  json += "\"webId\":" + String(m.webId) + ",";
  json += "\"id\":\"" + jsonEscape(m.id) + "\",";
  json += "\"origin\":\"" + jsonEscape(m.originNode) + "\",";
  json += "\"fromSession\":\"" + jsonEscape(m.fromSession) + "\",";
  json += "\"toSession\":\"" + jsonEscape(m.toSession) + "\",";
  json += "\"sender\":\"" + jsonEscape(m.sender) + "\",";
  json += "\"room\":\"" + jsonEscape(m.room) + "\",";
  json += "\"text\":\"" + jsonEscape(m.text) + "\",";
  json += "\"kind\":\"" + jsonEscape(m.kind) + "\",";
  json += "\"status\":\"" + jsonEscape(m.status) + "\",";
  json += "\"time\":\"" + meshTimeText(m.meshTimeUs) + "\",";
  json += "\"local\":" + String(m.local ? "true" : "false");
  json += "}";
  return json;
}

String usersJson() {
  String json = "[";
  bool first = true;
  for (int i = 0; i < MAX_LOCAL_USERS; i++) {
    if (!localUsers[i].active) continue;
    if (!first) json += ",";
    first = false;
    json += "{\"sessionId\":\"" + jsonEscape(localUsers[i].sessionId) + "\",\"nick\":\"" + jsonEscape(localUsers[i].nick) + "\",\"node\":\"" + String(nodeId, HEX) + "\",\"nodeName\":\"" + jsonEscape(nodeName) + "\",\"room\":\"" + jsonEscape(localUsers[i].room) + "\",\"local\":true}";
  }
  for (int i = 0; i < MAX_REMOTE_USERS; i++) {
    if (!remoteUsers[i].active) continue;
    if (!first) json += ",";
    first = false;
    json += "{\"sessionId\":\"" + jsonEscape(remoteUsers[i].sessionId) + "\",\"nick\":\"" + jsonEscape(remoteUsers[i].nick) + "\",\"node\":\"" + jsonEscape(remoteUsers[i].node) + "\",\"nodeName\":\"" + jsonEscape(remoteUsers[i].node) + "\",\"room\":\"" + jsonEscape(remoteUsers[i].room) + "\",\"local\":false}";
  }
  json += "]";
  return json;
}

String nodesJson() {
  SimpleList<uint32_t> nodes = mesh.getNodeList();
  String json = "[";
  bool first = true;
  for (auto &&id : nodes) {
    if (!first) json += ",";
    first = false;
    json += "\"" + String(id, HEX) + "\"";
  }
  json += "]";
  return json;
}

String stateJson() {
  String json = "{\"type\":\"state\",";
  json += "\"nodeId\":\"" + String(nodeId, HEX) + "\",";
  json += "\"nodeName\":\"" + jsonEscape(nodeName) + "\",";
  json += "\"meshSsid\":\"" + String(MESH_PREFIX) + "\",";
  json += "\"ip\":\"" + WiFi.softAPIP().toString() + "\",";
  json += "\"host\":\"" + jsonEscape(mdnsHost) + "\",";
  json += "\"clients\":" + String(webSocket.connectedClients()) + ",";
  json += "\"users\":" + usersJson() + ",";
  json += "\"nodes\":" + nodesJson() + "}";
  return json;
}

String historyJson() {
  String json = "{\"type\":\"history\",\"messages\":[";
  for (int i = 0; i < messageCount; i++) {
    if (i) json += ",";
    int idx = (messageStart + i) % MAX_MESSAGES;
    json += messageJson(messages[idx]);
  }
  json += "]}";
  return json;
}

void wsBroadcast(String payload) {
  webSocket.broadcastTXT(payload);
}

void pushState() {
  String json = stateJson();
  wsBroadcast(json);
}

void pushMessage(const ChatMessage &m) {
  String json = "{\"type\":\"message\",\"message\":" + messageJson(m) + "}";
  wsBroadcast(json);
}

void pushReceipt(const String &id, const String &kind) {
  String json = "{\"type\":\"receipt\",\"id\":\"" + jsonEscape(id) + "\",\"kind\":\"" + jsonEscape(kind) + "\"}";
  wsBroadcast(json);
}

void saveHistoryNow() {
  prefs.begin("hist", false);
  prefs.clear();
  prefs.putUInt("count", messageCount);
  for (int i = 0; i < messageCount; i++) {
    int idx = (messageStart + i) % MAX_MESSAGES;
    ChatMessage &m = messages[idx];
    String row = m.id + "\t" + m.originNode + "\t" + m.fromSession + "\t" + m.toSession + "\t" + m.sender + "\t" + m.room + "\t" + m.kind + "\t" + m.status + "\t" + m.text;
    prefs.putString(("m" + String(i)).c_str(), row);
  }
  prefs.end();
  historyDirty = false;
}

void maybeSaveHistory() {
  if (historyDirty && millis() - lastHistoryChangeMs > HISTORY_SAVE_DELAY_MS) saveHistoryNow();
}

void loadHistory() {
  prefs.begin("hist", true);
  int count = min((int)prefs.getUInt("count", 0), MAX_MESSAGES);
  for (int i = 0; i < count; i++) {
    String row = prefs.getString(("m" + String(i)).c_str(), "");
    int p[8];
    p[0] = row.indexOf('\t');
    for (int n = 1; n < 8; n++) p[n] = row.indexOf('\t', p[n - 1] + 1);
    bool ok = true;
    for (int n = 0; n < 8; n++) if (p[n] < 0) ok = false;
    if (!ok) continue;
    String id = row.substring(0, p[0]);
    storeMessage(id, row.substring(p[0] + 1, p[1]), row.substring(p[1] + 1, p[2]), row.substring(p[2] + 1, p[3]), row.substring(p[3] + 1, p[4]), row.substring(p[4] + 1, p[5]), row.substring(p[7] + 1), row.substring(p[5] + 1, p[6]), false, row.substring(p[6] + 1, p[7]), mesh.getNodeTime());
    addSeen(id);
  }
  prefs.end();
  historyDirty = false;
}

bool sendMeshJson(JsonDocument &doc) {
  String out;
  serializeJson(doc, out);
  bool ok = mesh.sendBroadcast(out);
  if (ok) meshTxCount++;
  return ok;
}

void sendReceipt(const String &msgId, const String &kind) {
  StaticJsonDocument<256> doc;
  doc["type"] = "receipt";
  doc["id"] = msgId;
  doc["kind"] = kind;
  doc["fromNode"] = String(nodeId, HEX);
  doc["ttl"] = MESSAGE_TTL;
  if (sendMeshJson(doc)) receiptTxCount++;
}

void sendPresence() {
  StaticJsonDocument<1024> doc;
  doc["type"] = "presence";
  doc["node"] = String(nodeId, HEX);
  doc["nodeName"] = nodeName;
  JsonArray users = doc.createNestedArray("users");
  for (int i = 0; i < MAX_LOCAL_USERS; i++) {
    if (!localUsers[i].active) continue;
    JsonObject u = users.createNestedObject();
    u["sessionId"] = localUsers[i].sessionId;
    u["nick"] = localUsers[i].nick;
    u["room"] = localUsers[i].room;
    u["admin"] = localUsers[i].admin;
  }
  sendMeshJson(doc);
}

void sendChat(LocalUser &u, const String &room, const String &to, const String &text, const String &kind) {
  String id = msgId();
  uint64_t nowUs = mesh.getNodeTime();
  addSeen(id);
  ChatMessage &m = storeMessage(id, String(nodeId, HEX), u.sessionId, to, u.nick, room, text, kind, true, "sending", nowUs);
  pushMessage(m);

  StaticJsonDocument<768> doc;
  doc["type"] = "chat";
  doc["id"] = id;
  doc["origin"] = String(nodeId, HEX);
  doc["fromSession"] = u.sessionId;
  doc["toSession"] = to;
  doc["sender"] = u.nick;
  doc["room"] = room;
  doc["kind"] = kind;
  doc["text"] = text;
  doc["meshTimeUs"] = nowUs;
  doc["ttl"] = MESSAGE_TTL;
  bool queued = sendMeshJson(doc);
  m.status = queued ? "sent" : "failed";
  pushMessage(m);
  Serial.printf("Local send %s id=%s kind=%s room=%s\n", queued ? "queued" : "failed", id.c_str(), kind.c_str(), room.c_str());
}

void handlePresence(JsonDocument &doc) {
  String node = doc["node"] | "";
  JsonArray users = doc["users"].as<JsonArray>();
  for (JsonObject u : users) {
    upsertRemoteUser(u["sessionId"] | "", clean(u["nick"] | "Guest", MAX_NAME_LEN), node, clean(u["room"] | "general", MAX_ROOM_LEN), u["admin"] | false);
  }
  pushState();
}

bool shouldDisplayLocal(const ChatMessage &m, const LocalUser &u) {
  if (m.kind == "dm") return m.toSession == u.sessionId || m.fromSession == u.sessionId;
  if (m.kind == "admin") return u.admin;
  return true;
}

void handleChat(JsonDocument &doc) {
  String id = doc["id"] | "";
  if (id.length() == 0) return;
  if (hasSeen(id)) {
    duplicateCount++;
    return;
  }
  addSeen(id);

  String kind = clean(doc["kind"] | "chat", MAX_ROOM_LEN);
  String room = clean(doc["room"] | "general", MAX_ROOM_LEN);
  String text = clean(doc["text"] | "", MAX_TEXT_LEN);
  String fromSession = doc["fromSession"] | "";
  String toSession = doc["toSession"] | "";
  ChatMessage &m = storeMessage(id, doc["origin"] | "", fromSession, toSession, clean(doc["sender"] | "unknown", MAX_NAME_LEN), room, text, kind, false, "delivered", doc["meshTimeUs"] | mesh.getNodeTime());
  pushMessage(m);
  Serial.printf("Mesh chat received id=%s kind=%s room=%s from=%s\n", id.c_str(), kind.c_str(), room.c_str(), fromSession.c_str());

  for (int i = 0; i < MAX_LOCAL_USERS; i++) {
    if (localUsers[i].active && shouldDisplayLocal(m, localUsers[i])) {
      sendReceipt(id, "delivered");
      Serial.printf("Delivery receipt sent for %s\n", id.c_str());
      break;
    }
  }
}

void updateLocalMessageStatus(const String &id, const String &kind) {
  ChatMessage *m = findMessage(id);
  if (m && m->local) {
    m->status = kind;
    historyDirty = true;
    lastHistoryChangeMs = millis();
    pushReceipt(id, kind);
    pushMessage(*m);
    Serial.printf("Receipt received id=%s kind=%s\n", id.c_str(), kind.c_str());
  }
}

void handleReceipt(JsonDocument &doc) {
  String id = doc["id"] | "";
  String kind = doc["kind"] | "delivered";
  updateLocalMessageStatus(id, kind);
  receiptRxCount++;
}

void handleMeshMessage(uint32_t from, String &msg) {
  (void)from;
  meshRxCount++;
  StaticJsonDocument<1024> doc;
  DeserializationError err = deserializeJson(doc, msg);
  if (err) return;
  String type = doc["type"] | "";
  if (type == "presence") handlePresence(doc);
  else if (type == "chat") handleChat(doc);
  else if (type == "receipt") handleReceipt(doc);
}

void pruneUsers() {
  uint32_t now = millis();
  bool changed = false;
  for (int i = 0; i < MAX_REMOTE_USERS; i++) {
    if (remoteUsers[i].active && now - remoteUsers[i].lastSeenMs > USER_TIMEOUT_MS) {
      remoteUsers[i].active = false;
      changed = true;
    }
  }
  if (changed) pushState();
}

String adminJson() {
  String json = "{\"nodeId\":\"" + String(nodeId, HEX) + "\",";
  json += "\"nodeName\":\"" + jsonEscape(nodeName) + "\",";
  json += "\"meshSsid\":\"" + String(MESH_PREFIX) + "\",";
  json += "\"ip\":\"" + WiFi.softAPIP().toString() + "\",";
  json += "\"uptimeMs\":" + String(millis() - bootMs) + ",";
  json += "\"freeHeap\":" + String(ESP.getFreeHeap()) + ",";
  json += "\"meshPeers\":" + nodesJson() + ",";
  json += "\"localUsers\":" + String(webSocket.connectedClients()) + ",";
  json += "\"messageCount\":" + String(messageCount) + ",";
  json += "\"meshRx\":" + String(meshRxCount) + ",";
  json += "\"meshTx\":" + String(meshTxCount) + ",";
  json += "\"duplicates\":" + String(duplicateCount) + ",";
  json += "\"receiptsRx\":" + String(receiptRxCount) + ",";
  json += "\"receiptsTx\":" + String(receiptTxCount) + "}";
  return json;
}

String portalHtml() {
  String html = "<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'><meta http-equiv='refresh' content='4'><title>Mesh Portal</title><style>body{font-family:Arial;background:#0d1117;color:#e6edf3;margin:0}main{max-width:720px;margin:0 auto;padding:18px}.card{display:block;background:#151b23;border:1px solid #303a46;border-radius:14px;padding:14px;margin:10px 0;color:#e6edf3;text-decoration:none}.muted{color:#8b949e}</style></head><body><main><h1>ESP Mesh Chat</h1><p class='muted'>Open this nearby node. Mesh messages route across other ESP32 nodes automatically.</p>";
  html += "<a class='card' href='/'><strong>" + htmlEscape(nodeName) + "</strong><br><span class='muted'>Node " + String(nodeId, HEX) + " / " + WiFi.softAPIP().toString() + "</span></a>";
  html += "<a class='card' href='/admin'>Admin diagnostics</a></main></body></html>";
  return html;
}

void redirectCaptive() {
  server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/portal", true);
  server.send(302, "text/plain", "");
}

void setupWeb() {
  server.on("/", []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html", INDEX_HTML);
  });
  server.on("/portal", []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/html", portalHtml());
  });
  server.on("/admin", []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html", ADMIN_HTML);
  });
  server.on("/api/admin", []() { server.send(200, "application/json", adminJson()); });
  server.on("/api/state", []() { server.send(200, "application/json", stateJson()); });
  server.on("/generate_204", redirectCaptive);
  server.on("/hotspot-detect.html", redirectCaptive);
  server.on("/connecttest.txt", redirectCaptive);
  server.onNotFound([]() { redirectCaptive(); });
  server.begin();

  webSocket.begin();
  webSocket.onEvent([](uint8_t num, WStype_t type, uint8_t *payload, size_t length) {
    if (type == WStype_CONNECTED) {
      String state = stateJson();
      String history = historyJson();
      webSocket.sendTXT(num, state);
      webSocket.sendTXT(num, history);
    } else if (type == WStype_DISCONNECTED) {
      LocalUser *u = findLocalByWs(num);
      if (u) u->active = false;
      sendPresence();
      pushState();
    } else if (type == WStype_TEXT) {
      StaticJsonDocument<768> doc;
      if (deserializeJson(doc, payload, length)) return;
      String t = doc["type"] | "";
      if (t == "hello") {
        String pass = doc["adminPass"] | "";
        bool isAdmin = (doc["admin"] | false) && pass == ADMIN_PASSWORD;
        LocalUser *u = upsertLocalUser(num, doc["sessionId"] | makeSessionFallback(num), doc["nick"] | "Guest", doc["room"] | "general", isAdmin);
        if (u) {
          sendPresence();
          pushState();
        }
      } else if (t == "send") {
        LocalUser *u = findLocalBySession(doc["sessionId"] | "");
        if (!u) u = findLocalByWs(num);
        if (!u) return;
        String kind = doc["kind"] | "chat";
        String room = clean(doc["room"] | "general", MAX_ROOM_LEN);
        if (kind == "admin" && !u->admin) return;
        sendChat(*u, room, doc["to"] | "", clean(doc["text"] | "", MAX_TEXT_LEN), kind);
      } else if (t == "read") {
        String id = doc["id"] | "";
        updateLocalMessageStatus(id, "read");
        sendReceipt(id, "read");
      }
    }
  });
}

void setupMesh() {
  mesh.setDebugMsgTypes(ERROR | STARTUP | CONNECTION);
  mesh.init(MESH_PREFIX, MESH_PASSWORD, &meshScheduler, MESH_PORT, WIFI_AP_STA, MESH_CHANNEL);
  mesh.onReceive(&handleMeshMessage);
  mesh.onNewConnection([](uint32_t id) {
    Serial.printf("Mesh node connected: %u\n", id);
    sendPresence();
    pushState();
  });
  mesh.onChangedConnections([]() {
    Serial.println("Mesh topology changed");
    sendPresence();
    pushState();
  });
  mesh.onNodeTimeAdjusted([](int32_t offset) {
    Serial.printf("Mesh time adjusted: %d\n", offset);
  });
}

void setupMDNS() {
  mdnsHost = "mesh-chat-" + String(nodeId, HEX);
  if (MDNS.begin(mdnsHost.c_str())) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    MDNS.addService("ws", "tcp", WS_PORT);
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);
  bootMs = millis();
  WiFi.setSleep(false);
  setupMesh();
  nodeId = mesh.getNodeId();
  nodeName = "Node-" + String(nodeId, HEX);
  setupMDNS();
  dnsServer.start(DNS_PORT, "*", WiFi.softAPIP());
  loadHistory();
  setupWeb();
  Serial.printf("Mesh chat ready. Node %s AP IP %s\n", String(nodeId, HEX).c_str(), WiFi.softAPIP().toString().c_str());
}

void loop() {
  mesh.update();
  dnsServer.processNextRequest();
  server.handleClient();
  webSocket.loop();
  maybeSaveHistory();
  pruneUsers();

  uint32_t now = millis();
  if (now - lastPresenceMs > PRESENCE_INTERVAL_MS) {
    lastPresenceMs = now;
    sendPresence();
    pushState();
  }
}
