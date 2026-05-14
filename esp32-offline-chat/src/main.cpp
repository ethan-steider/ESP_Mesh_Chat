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

#ifndef ESP_CHAT_ADMIN_PASSWORD
#define ESP_CHAT_ADMIN_PASSWORD "admin123"
#endif
static const char *ADMIN_PASSWORD = ESP_CHAT_ADMIN_PASSWORD;

static const uint32_t PRESENCE_INTERVAL_MS = 3000;
static const uint32_t HISTORY_SAVE_DELAY_MS = 2500;
static const uint32_t USER_TIMEOUT_MS = 20000;
static const uint32_t MESSAGE_TTL = 8;

static const int MAX_LOCAL_USERS = 8;
static const int MAX_REMOTE_USERS = 48;
static const int MAX_MESSAGES = 120;
static const int MAX_SEEN = 180;
static const int MAX_TEXT_LEN = 1200;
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
:root{color-scheme:dark;--bg:#090b0e;--rail:#0f141a;--panel:#151b22;--panel2:#1b242d;--soft:#202b34;--line:#2a3540;--text:#edf3f7;--muted:#8d9aa7;--accent:#38d6b9;--blue:#75a7ff;--amber:#ffcc66;--red:#ff6b6b;--good:#57d68d;--shadow:0 18px 50px rgba(0,0,0,.34)}
*{box-sizing:border-box}body{margin:0;background:radial-gradient(circle at 30% -10%,#17242a 0,#090b0e 34%,#090b0e 100%);color:var(--text);font-family:Inter,ui-sans-serif,system-ui,-apple-system,Segoe UI,Arial,sans-serif;letter-spacing:0}
button,input{font:inherit}button{cursor:pointer}.app{display:grid;grid-template-columns:330px 1fr;height:100vh;min-height:620px}
.rail{background:rgba(15,20,26,.96);border-right:1px solid var(--line);padding:16px;overflow:auto}.brand{display:flex;align-items:center;gap:12px;margin-bottom:16px}.mark{width:40px;height:40px;border-radius:8px;background:linear-gradient(135deg,var(--accent),var(--blue));color:#04100f;display:grid;place-items:center;font-weight:900}.brand h1{font-size:18px;margin:0}.sub{color:var(--muted);font-size:12px}.panel{border:1px solid var(--line);background:rgba(21,27,34,.78);border-radius:8px;padding:10px;margin:10px 0}.panelHead,.label{display:flex;align-items:center;justify-content:space-between;color:var(--muted);font-size:11px;text-transform:uppercase;letter-spacing:.08em;margin-bottom:8px}
.profile{display:flex;justify-content:space-between;align-items:center;gap:8px}.profile strong{display:block;overflow:hidden;text-overflow:ellipsis}.chip,.statusChip{border:1px solid var(--line);background:var(--soft);border-radius:999px;padding:4px 8px;color:var(--muted);font-size:12px;white-space:nowrap}.statusChip.live{color:#052014;background:var(--good);border-color:var(--good)}.statusChip.ready{color:#04100f;background:var(--accent);border-color:var(--accent)}.statusChip.warn{color:#241500;background:var(--amber);border-color:var(--amber)}
.metrics{display:grid;grid-template-columns:1fr 1fr;gap:8px}.metric{border:1px solid var(--line);background:#121922;border-radius:8px;padding:9px}.metric b{display:block;font-size:22px}.metric span{display:block;color:var(--muted);font-size:11px;margin-top:2px}.notice{border:1px solid rgba(255,204,102,.45);background:rgba(255,204,102,.12);color:#ffe0a3;border-radius:8px;padding:9px;font-size:13px;margin:10px 0}.hidden{display:none!important}
.navBtn,.userBtn,.ghost,.miniBtn{display:flex;align-items:center;justify-content:space-between;gap:8px;width:100%;border:1px solid var(--line);background:var(--panel);color:var(--text);border-radius:8px;padding:10px;margin:7px 0;text-decoration:none}.navBtn.active{border-color:var(--accent);background:rgba(56,214,185,.12);box-shadow:inset 3px 0 0 var(--accent)}.navBtn small,.userBtn small{color:var(--muted)}.badge{background:var(--red);color:white;border-radius:999px;font-size:11px;padding:2px 7px}.dot{width:8px;height:8px;background:var(--good);border-radius:50%;display:inline-block;margin-right:7px}
.field{width:100%;border:1px solid var(--line);background:var(--panel2);color:var(--text);border-radius:8px;padding:10px;outline:none}.field:focus{border-color:var(--accent);box-shadow:0 0 0 3px rgba(56,214,185,.14)}.row{display:flex;gap:8px;align-items:center}.row>.field{min-width:0}.check{display:flex;align-items:center;gap:8px;color:var(--muted);font-size:13px;margin-top:8px}.check input{accent-color:var(--accent)}
main{display:flex;flex-direction:column;min-width:0}.topbar{height:64px;border-bottom:1px solid var(--line);display:flex;align-items:center;justify-content:space-between;gap:12px;padding:0 18px;background:rgba(12,16,20,.78);backdrop-filter:blur(14px)}.topbar .ghost{width:auto;margin:0;padding:9px 12px}.titleBlock strong{font-size:18px}.titleBlock span{display:block;color:var(--muted);font-size:12px;margin-top:2px}.menuBtn{display:none}
.messages{flex:1;overflow:auto;padding:18px 22px}.empty{height:100%;display:grid;place-items:center;color:var(--muted)}.msg{display:flex;margin:11px 0;animation:fade .16s ease-out}.msg.mine{justify-content:flex-end}.bubble{max-width:min(780px,82%);background:rgba(21,27,34,.92);border:1px solid var(--line);border-radius:8px;padding:11px 12px;box-shadow:0 10px 28px rgba(0,0,0,.12)}.mine .bubble{background:rgba(25,62,57,.95);border-color:#277769}.emergency .bubble{background:rgba(58,19,24,.95);border-color:#b73b47}.dm .bubble{background:rgba(23,35,60,.95);border-color:#4569b6}
.meta{display:flex;align-items:center;gap:7px;flex-wrap:wrap;color:var(--muted);font-size:12px;margin-bottom:6px}.text{white-space:pre-wrap;word-break:break-word;line-height:1.42}
.composer{border-top:1px solid var(--line);background:rgba(15,20,26,.96);padding:12px 18px;display:grid;grid-template-columns:1fr 112px;gap:10px}.sendBtn{border:1px solid var(--accent);background:var(--accent);color:#04100f;border-radius:8px;font-weight:850;padding:0 18px}.ghost,.miniBtn{justify-content:center;background:var(--panel2);color:var(--text)}.miniBtn{padding:10px;margin:0}.modal{position:fixed;inset:0;background:rgba(0,0,0,.74);display:flex;align-items:center;justify-content:center;padding:18px;z-index:4}.box{width:min(440px,100%);background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:18px;box-shadow:var(--shadow)}.box h2{margin:0 0 8px}.box p{color:var(--muted)}
@keyframes fade{from{opacity:0;transform:translateY(4px)}to{opacity:1;transform:translateY(0)}}@media(max-width:860px){.app{grid-template-columns:1fr;min-height:100vh}.rail{position:absolute;inset:0 auto 0 0;width:min(330px,92vw);z-index:3;box-shadow:var(--shadow)}.sidebarHidden .rail{display:none}.menuBtn{display:flex}.composer{grid-template-columns:1fr}.bubble{max-width:96%}}
</style>
</head>
<body>
<div class="app sidebarHidden" id="app">
<aside class="rail">
  <div class="brand"><div class="mark">MC</div><div><h1>Mesh Chat</h1><span class="sub" id="nodeMini">node pending</span></div></div>
  <section class="panel"><div class="panelHead">Session <span id="ws" class="statusChip">...</span></div><div class="profile"><strong id="me">Not signed in</strong><span class="chip" id="role">guest</span></div></section>
  <section class="panel"><div class="panelHead">Network</div><div class="metrics" id="metrics"></div><div class="notice hidden" id="remoteNotice"></div><a class="miniBtn" href="/admin">Admin diagnostics</a></section>
  <section class="panel"><div class="panelHead">Channels</div>
    <button class="navBtn active" data-room="general"><span># general</span><small>open</small></button>
    <button class="navBtn" data-room="emergency"><span>! emergency</span><span id="emBadge"></span></button>
    <button class="navBtn" data-room="admin"><span># admin</span><small>locked</small></button>
  </section>
  <section class="panel"><div class="panelHead">Direct</div><div id="dmList"></div></section>
  <section class="panel"><div class="panelHead">Users</div><div id="users"></div></section>
  <section class="panel">
    <div class="panelHead">Security <span id="encState" class="statusChip">off</span></div>
    <label class="check"><input type="checkbox" id="encToggle"> E2E message bodies</label>
    <input id="encPass" class="field" type="password" placeholder="Shared passphrase" autocomplete="off">
    <label class="check"><input type="checkbox" id="rememberKey"> Remember on this browser</label>
  </section>
</aside>
<main>
  <header class="topbar"><button class="ghost menuBtn" onclick="toggleSide()">Menu</button><div class="titleBlock"><strong id="roomTitle"># general</strong><span id="roomSub">live mesh room</span></div><span id="status" class="statusChip">connecting</span></header>
  <section id="messages" class="messages"></section>
  <section class="composer">
    <input id="text" class="field" maxlength="260" placeholder="Message">
    <button id="send" class="sendBtn">Send</button>
  </section>
</main>
</div>
<div class="modal hidden" id="login"><div class="box">
  <h2>Join offline mesh chat</h2>
  <p>Nickname is local to this browser session.</p>
  <input id="nick" class="field" maxlength="24" placeholder="Nickname">
  <p><input id="adminPass" class="field" type="password" placeholder="Admin password, optional"></p>
  <button id="join">Join</button>
</div></div>
<script>
const $=id=>document.getElementById(id);const E2E_ITERS=900;let ws,me=localStorage.meshNick||'',admin=false,room=localStorage.meshRoom||'general',dmTarget='',messages=[],users=[],state={},readSent={},decodeCache={},keyCache=null;
function esc(s){return String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
function sid(){let s=localStorage.meshSession;if(!s){s='u'+Math.random().toString(16).slice(2)+Date.now().toString(16);localStorage.meshSession=s;}return s}
function title(){return dmTarget?'DM '+(users.find(u=>u.sessionId===dmTarget)?.nick||dmTarget.slice(0,6)):room==='emergency'?'! emergency':'# '+room}
function showLogin(){if(me){$('nick').value=me;$('login').classList.add('hidden')}else $('login').classList.remove('hidden')}
function setStatus(id,text,cls){let e=$(id);e.textContent=text;e.className='statusChip '+(cls||'')}
function connect(){ws=new WebSocket(`ws://${location.hostname}:81/`);ws.onopen=()=>{setStatus('ws','live','live');setStatus('status','live','live');if(me)hello()};ws.onclose=()=>{setStatus('ws','offline','warn');setStatus('status','reconnecting','warn');setTimeout(connect,1200)};ws.onmessage=e=>handle(JSON.parse(e.data))}
function hello(){if(!ws||ws.readyState!==1)return;let pass=$('adminPass').value||'';ws.send(JSON.stringify({type:'hello',sessionId:sid(),nick:me,room,admin:!!pass,adminPass:pass}));$('me').textContent=me;$('login').classList.add('hidden')}
function handle(m){if(m.type==='state'){state=m;users=m.users||[];let mine=users.find(u=>u.sessionId===sid());if(mine)admin=!!mine.admin;renderSide();renderSecurity()} if(m.type==='history'){messages=m.messages||[];renderMsgs()} if(m.type==='message'){upsert(m.message); if(m.message.kind==='emergency'&&room!=='emergency')$('emBadge').textContent='new'} if(m.type==='receipt'){let x=messages.find(v=>v.id===m.id);if(x){x.status=m.kind;renderMsgs()}}}
function upsert(m){let i=messages.findIndex(x=>x.id===m.id);if(i>=0)messages[i]=m;else messages.push(m);messages=messages.slice(-120);renderMsgs()}
function visible(m){if(dmTarget)return m.kind==='dm'&&(m.fromSession===dmTarget||m.toSession===dmTarget||(m.fromSession===sid()&&m.toSession===dmTarget));return m.room===room&&m.kind!=='dm'}
function renderMsgs(){let at=$('messages').scrollTop+$('messages').clientHeight+60>=$('messages').scrollHeight;let shown=messages.filter(visible);$('messages').innerHTML=shown.length?shown.map(renderMsg).join(''):'<div class="empty">No messages</div>';shown.forEach(m=>{if(m.fromSession!==sid()&&!readSent[m.id]&&ws&&ws.readyState===1){readSent[m.id]=1;ws.send(JSON.stringify({type:'read',id:m.id}))}});if(at)$('messages').scrollTop=$('messages').scrollHeight}
function renderMsg(m){let mine=m.fromSession===sid(),d=decodePayload(m.text||''),st=mine?`<span>${esc(m.status||'')}</span>`:'',sec=d.encrypted?`<span>${d.locked?'locked':d.failed?'key mismatch':'E2E'}</span>`:'<span>open</span>';return `<div class="msg ${mine?'mine':''} ${m.kind==='emergency'?'emergency':''} ${m.kind==='dm'?'dm':''}"><div class="bubble"><div class="meta"><strong>${esc(m.sender)}</strong><span>${esc(m.time||'mesh time')}</span>${st}${sec}</div><div class="text">${esc(d.text)}</div></div></div>`}
function renderSide(){let peers=(state.nodes||[]).length,total=peers+1,browsers=state.clients||0,online=users.length,remote=users.filter(u=>!u.local).length;$('nodeMini').textContent=`${state.nodeName||'node'} / ${state.ip||''}`;$('role').textContent=admin?'admin':'guest';$('me').textContent=me||'Not signed in';$('metrics').innerHTML=`<div class="metric"><b>${total}</b><span>Total ESP32 nodes</span></div><div class="metric"><b>${peers}</b><span>Mesh peers</span></div><div class="metric"><b>${browsers}</b><span>Browser clients</span></div><div class="metric"><b>${online}</b><span>Online users</span></div>`;let warn=$('remoteNotice');warn.textContent=peers>0&&remote===0?'Remote mesh nodes are present, but no remote browser users are active. Delivery and read receipts need an active browser session.':'';warn.classList.toggle('hidden',!warn.textContent);$('users').innerHTML=users.map(u=>`<button class="userBtn" onclick="dm('${u.sessionId}')"><span><span class="dot"></span>${esc(u.nick)}</span><small>${u.local?'local':esc(u.nodeName||u.node||'remote')}</small></button>`).join('')||'<div class="sub">No users</div>';$('dmList').innerHTML=users.filter(u=>u.sessionId!==sid()).slice(0,8).map(u=>`<button class="navBtn" onclick="dm('${u.sessionId}')"><span>@ ${esc(u.nick)}</span><small>${u.local?'local':'mesh'}</small></button>`).join('')||'<div class="sub">No direct targets</div>'}
function send(){let text=$('text').value.trim();if(!text)return;if(room==='admin'&&!admin){alert('Admin password required');return}let kind=dmTarget?'dm':room==='emergency'?'emergency':room==='admin'?'admin':'chat',body=text;if(encryptionOn()){let key=getE2EKey();if(!key){alert('Set the shared E2E passphrase first.');return}body=encryptPayload({v:1,text},key)}if(body.length>1120){alert('Message is too large after encryption.');return}ws.send(JSON.stringify({type:'send',sessionId:sid(),room,to:dmTarget,text:body,kind}));$('text').value=''}
function dm(id){dmTarget=id;document.querySelectorAll('.navBtn').forEach(b=>b.classList.remove('active'));updateRoomHeader();renderMsgs()}
function toggleSide(){$('app').classList.toggle('sidebarHidden')}
function updateRoomHeader(){$('roomTitle').textContent=title();$('roomSub').textContent=dmTarget?'private session route':room==='emergency'?'priority traffic':'live mesh room'}
document.querySelectorAll('.navBtn[data-room]').forEach(b=>b.onclick=()=>{dmTarget='';room=b.dataset.room;localStorage.meshRoom=room;document.querySelectorAll('.navBtn[data-room]').forEach(x=>x.classList.remove('active'));b.classList.add('active');if(room==='emergency')$('emBadge').textContent='';updateRoomHeader();renderMsgs();if(ws&&ws.readyState===1)hello()});

function utf8(s){return new TextEncoder().encode(s)}function text8(b){return new TextDecoder().decode(b)}function cat(){let n=0;for(let a of arguments)n+=a.length;let o=new Uint8Array(n),p=0;for(let a of arguments){o.set(a,p);p+=a.length}return o}
function b64(a){let s='';for(let i=0;i<a.length;i+=8192)s+=String.fromCharCode.apply(null,a.slice(i,i+8192));return btoa(s)}function unb64(s){let b=atob(s),a=new Uint8Array(b.length);for(let i=0;i<b.length;i++)a[i]=b.charCodeAt(i);return a}
const K=[1116352408,1899447441,3049323471,3921009573,961987163,1508970993,2453635748,2870763221,3624381080,310598401,607225278,1426881987,1925078388,2162078206,2614888103,3248222580,3835390401,4022224774,264347078,604807628,770255983,1249150122,1555081692,1996064986,2554220882,2821834349,2952996808,3210313671,3336571891,3584528711,113926993,338241895,666307205,773529912,1294757372,1396182291,1695183700,1986661051,2177026350,2456956037,2730485921,2820302411,3259730800,3345764771,3516065817,3600352804,4094571909,275423344,430227734,506948616,659060556,883997877,958139571,1322822218,1537002063,1747873779,1955562222,2024104815,2227730452,2361852424,2428436474,2756734187,3204031479,3329325298];
function rr(x,n){return(x>>>n)|(x<<(32-n))}function sha256(m){let l=m.length,t=l+1+((64-((l+9)%64))%64)+8,d=new Uint8Array(t);d.set(m);d[l]=128;let bits=l*8,hi=Math.floor(bits/4294967296),lo=bits>>>0;for(let i=0;i<4;i++){d[t-8+i]=(hi>>>(24-8*i))&255;d[t-4+i]=(lo>>>(24-8*i))&255}let h=[1779033703,3144134277,1013904242,2773480762,1359893119,2600822924,528734635,1541459225],w=new Uint32Array(64);for(let o=0;o<t;o+=64){for(let i=0;i<16;i++)w[i]=((d[o+4*i]<<24)|(d[o+4*i+1]<<16)|(d[o+4*i+2]<<8)|d[o+4*i+3])>>>0;for(let i=16;i<64;i++){let s0=rr(w[i-15],7)^rr(w[i-15],18)^(w[i-15]>>>3),s1=rr(w[i-2],17)^rr(w[i-2],19)^(w[i-2]>>>10);w[i]=(w[i-16]+s0+w[i-7]+s1)>>>0}let a=h[0],b=h[1],c=h[2],e=h[4],f=h[5],g=h[6],hh=h[7],dv=h[3];for(let i=0;i<64;i++){let S1=rr(e,6)^rr(e,11)^rr(e,25),ch=(e&f)^((~e)&g),t1=(hh+S1+ch+K[i]+w[i])>>>0,S0=rr(a,2)^rr(a,13)^rr(a,22),maj=(a&b)^(a&c)^(b&c),t2=(S0+maj)>>>0;hh=g;g=f;f=e;e=(dv+t1)>>>0;dv=c;c=b;b=a;a=(t1+t2)>>>0}h[0]=(h[0]+a)>>>0;h[1]=(h[1]+b)>>>0;h[2]=(h[2]+c)>>>0;h[3]=(h[3]+dv)>>>0;h[4]=(h[4]+e)>>>0;h[5]=(h[5]+f)>>>0;h[6]=(h[6]+g)>>>0;h[7]=(h[7]+hh)>>>0}let out=new Uint8Array(32);for(let i=0;i<8;i++){out[4*i]=h[i]>>>24;out[4*i+1]=h[i]>>>16;out[4*i+2]=h[i]>>>8;out[4*i+3]=h[i]}return out}
function hmac(k,m){if(k.length>64)k=sha256(k);let i=new Uint8Array(64),o=new Uint8Array(64);for(let n=0;n<64;n++){let v=k[n]||0;i[n]=v^54;o[n]=v^92}return sha256(cat(o,sha256(cat(i,m))))}
function pbkdf2(p,s,iters,len){let key=utf8(p),salt=utf8(s),blocks=Math.ceil(len/32),out=new Uint8Array(blocks*32);for(let b=1;b<=blocks;b++){let ctr=new Uint8Array([b>>>24,b>>>16,b>>>8,b]),u=hmac(key,cat(salt,ctr)),t=new Uint8Array(u);for(let i=1;i<iters;i++){u=hmac(key,u);for(let j=0;j<32;j++)t[j]^=u[j]}out.set(t,(b-1)*32)}return out.slice(0,len)}
function r32(a,i){return(a[i]|(a[i+1]<<8)|(a[i+2]<<16)|(a[i+3]<<24))>>>0}function w32(a,i,v){a[i]=v&255;a[i+1]=(v>>>8)&255;a[i+2]=(v>>>16)&255;a[i+3]=(v>>>24)&255}function rot(x,n){return((x<<n)|(x>>>(32-n)))>>>0}
function qr(x,a,b,c,d){x[a]=(x[a]+x[b])>>>0;x[d]=rot(x[d]^x[a],16);x[c]=(x[c]+x[d])>>>0;x[b]=rot(x[b]^x[c],12);x[a]=(x[a]+x[b])>>>0;x[d]=rot(x[d]^x[a],8);x[c]=(x[c]+x[d])>>>0;x[b]=rot(x[b]^x[c],7)}
function chacha(key,nonce,input){let out=new Uint8Array(input.length),pos=0,counter=1,cons=[1634760805,857760878,2036477234,1797285236];while(pos<input.length){let x=new Uint32Array(16);x.set(cons,0);for(let i=0;i<8;i++)x[4+i]=r32(key,4*i);x[12]=counter++;x[13]=r32(nonce,0);x[14]=r32(nonce,4);x[15]=r32(nonce,8);let orig=new Uint32Array(x);for(let i=0;i<10;i++){qr(x,0,4,8,12);qr(x,1,5,9,13);qr(x,2,6,10,14);qr(x,3,7,11,15);qr(x,0,5,10,15);qr(x,1,6,11,12);qr(x,2,7,8,13);qr(x,3,4,9,14)}let block=new Uint8Array(64);for(let i=0;i<16;i++)w32(block,4*i,(x[i]+orig[i])>>>0);for(let i=0;i<64&&pos+i<input.length;i++)out[pos+i]=input[pos+i]^block[i];pos+=64}return out}
function same(a,b){let d=a.length^b.length,n=Math.max(a.length,b.length);for(let i=0;i<n;i++)d|=(a[i]||0)^(b[i]||0);return d===0}
function pass(){return sessionStorage.meshPass||localStorage.meshPass||''}function encryptionOn(){return localStorage.meshEnc==='1'}function keySalt(){return 'ESPCHAT-E2E-v1|'+(state.meshSsid||'ESP-Mesh-Chat')}
function getE2EKey(){let p=pass();if(!p)return null;let salt=keySalt();if(keyCache&&keyCache.p===p&&keyCache.salt===salt)return keyCache;let raw=pbkdf2(p,salt,E2E_ITERS,64);keyCache={p,salt,enc:raw.slice(0,32),mac:raw.slice(32),fp:b64(sha256(raw).slice(0,4))};return keyCache}
function tag(k,n,c){return hmac(k.mac,cat(utf8('ESPCHAT-E2E-v1'),n,c)).slice(0,16)}function encryptPayload(obj,k){let n=new Uint8Array(12);crypto.getRandomValues(n);let c=chacha(k.enc,n,utf8(JSON.stringify(obj))),t=tag(k,n,c);return 'e2e1:'+b64(n)+':'+b64(c)+':'+b64(t)}
function decodePayload(raw){let ck=raw+'|'+(getE2EKey()?.fp||'none');if(decodeCache[ck])return decodeCache[ck];let out={text:raw,emergency:null,encrypted:false};try{if(raw.startsWith('e2e1:')){out.encrypted=true;let k=getE2EKey();if(!k){out.text='Encrypted message';out.locked=true;return decodeCache[ck]=out}let p=raw.split(':'),n=unb64(p[1]),c=unb64(p[2]),t=unb64(p[3]);if(!same(tag(k,n,c),t))throw Error('bad tag');out=norm(JSON.parse(text8(chacha(k.enc,n,c))),true)}else if(raw.trim().startsWith('{'))out=norm(JSON.parse(raw),false)}catch(e){out={text:raw.startsWith('e2e1:')?'Unable to decrypt message':raw,emergency:null,encrypted:raw.startsWith('e2e1:'),failed:raw.startsWith('e2e1:')}}return decodeCache[ck]=out}
function norm(v,encrypted){return v&&typeof v==='object'&&'text'in v?{text:String(v.text||''),encrypted}:{text:String(v),encrypted}}
function renderSecurity(){let on=encryptionOn(),has=!!pass();$('encToggle').checked=on;$('rememberKey').checked=!!localStorage.meshPass;if(document.activeElement!==$('encPass'))$('encPass').value=pass();setStatus('encState',on?(has?'ready':'needs key'):'off',on?(has?'ready':'warn'):'')}
$('encToggle').onchange=()=>{localStorage.meshEnc=$('encToggle').checked?'1':'0';decodeCache={};renderSecurity();renderMsgs()};$('encPass').onchange=()=>{let p=$('encPass').value;if($('rememberKey').checked){localStorage.meshPass=p;sessionStorage.removeItem('meshPass')}else{sessionStorage.meshPass=p;localStorage.removeItem('meshPass')}keyCache=null;decodeCache={};renderSecurity();renderMsgs()};$('rememberKey').onchange=()=>{$('encPass').onchange()};
$('send').onclick=send;$('text').onkeydown=e=>{if(e.key==='Enter')send()};$('join').onclick=()=>{me=$('nick').value.trim()||'Guest';localStorage.meshNick=me;hello()};showLogin();renderSecurity();connect();
document.querySelectorAll('.navBtn[data-room]').forEach(b=>{b.classList.toggle('active',b.dataset.room===room)});updateRoomHeader();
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
  value.replace("\t", " ");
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
    json += "{\"sessionId\":\"" + jsonEscape(localUsers[i].sessionId) + "\",\"nick\":\"" + jsonEscape(localUsers[i].nick) + "\",\"node\":\"" + String(nodeId, HEX) + "\",\"nodeName\":\"" + jsonEscape(nodeName) + "\",\"room\":\"" + jsonEscape(localUsers[i].room) + "\",\"local\":true,\"admin\":" + String(localUsers[i].admin ? "true" : "false") + "}";
  }
  for (int i = 0; i < MAX_REMOTE_USERS; i++) {
    if (!remoteUsers[i].active) continue;
    if (!first) json += ",";
    first = false;
    json += "{\"sessionId\":\"" + jsonEscape(remoteUsers[i].sessionId) + "\",\"nick\":\"" + jsonEscape(remoteUsers[i].nick) + "\",\"node\":\"" + jsonEscape(remoteUsers[i].node) + "\",\"nodeName\":\"" + jsonEscape(remoteUsers[i].node) + "\",\"room\":\"" + jsonEscape(remoteUsers[i].room) + "\",\"local\":false,\"admin\":" + String(remoteUsers[i].admin ? "true" : "false") + "}";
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

  StaticJsonDocument<2048> doc;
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
  StaticJsonDocument<2048> doc;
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
      StaticJsonDocument<2048> doc;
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
