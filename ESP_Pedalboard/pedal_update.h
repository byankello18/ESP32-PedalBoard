// pedal_update.h - "WIFI MODE": WiFi setup from your phone, then a web page for channel names, settings, assignments,
// groups, the network, firmware upload and updating straight from GitHub (see pedal_github.h).
//
// Entered on purpose from Settings -> WIFI MODE; the unit stops being a controller (no footswitches, MIDI or
// animations) so nothing competes with WiFi. Both buttons leave it (the unit restarts).
//
//   * No saved network: the unit starts its own hotspot (Pedalboard-Setup). Join it with your phone, open
//     192.168.4.1 (most phones open it by themselves), pick your network, type the password. It is saved.
//   * Saved network: the unit joins it and shows its address. Open that address in a browser (pedalboard.local also works).
//   * Hold the left button to forget the saved network.
// The web page only exists while the unit is in WiFi mode, and the unit keeps the rack state as it was.
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Update.h>
#include <ESPmDNS.h>

// Defined in the main sketch after this file is included.
void saveConfig();
void saveNames();
void saveGroupNames();
void saveTuner();
void applyBrightness();
void cleanName(char *dst, const char *src);
void ledTaskStart();                                              // keeps the LEDs breathing while the web server is busy
// Defined in pedal_github.h (included after this file).
static uint8_t ghChannel();
static void ghWebCheck();
static void ghWebInstall();
static void ghWebChannel();

#define UP_AP_NAME       "Pedalboard-Setup"
#define UP_AP_PASS       "pedalboard"
#define UP_JOIN_TIMEOUT  20000
#define UP_MAXNET        16

static WebServer upServer(80);
static DNSServer upDns;
static bool     upApMode = false, upServerOn = false, upMdnsOn = false;
static bool     upJoinPending = false, upCredsPending = false, upUploadFail = false, upUploadDone = false;
static uint32_t upForgetAt = 0, upJoinAt = 0, upJoinStart = 0, upRestartAt = 0, upLastBump = 0, upLostSince = 0, upBytes = 0;
static uint32_t upTotal = 0;
static char     upPendSsid[34], upPendPass[66];
static char     upNets[UP_MAXNET][34];
static int8_t   upNetRssi[UP_MAXNET];
static bool     upNetOpen[UP_MAXNET];
static uint8_t  upNetN = 0;
static volatile uint16_t upReason = 0, upShown = 0;                            // last WiFi disconnect reason code (set by the WiFi event task)

// WiFi tells us why a join attempt failed; turn the code into something readable on the screen.
static void upWifiEvent(WiFiEvent_t event, WiFiEventInfo_t info) {
  upReason = info.wifi_sta_disconnected.reason;
}
static const char *upReasonText(uint16_t r) {
  switch (r) {
    case 0: return "";
    case 2: case 15: case 202: case 204: return "WRONG PASSWORD?";
    case 201: return "NETWORK NOT FOUND";
    case 210: case 211: return "SECURITY NOT SUPPORTED";
    case 212: return "SIGNAL TOO WEAK";
    case 205: return "CONNECTION REFUSED";
    default: return "";
  }
}

static void upBump() { ui.version = ui.version + 1; }
static void upSet(uint8_t st) { upUi.state = st; upBump(); }
static void upMsg(const char *m) { strncpy(upUi.msg, m, sizeof(upUi.msg) - 1); upUi.msg[sizeof(upUi.msg) - 1] = 0; upBump(); }

// ---- networks the unit can see (strongest first, duplicates from several access points merged)
static void upScan() {
  upNetN = 0;
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (!s.length() || s.length() > 32) continue;
    int rssi = WiFi.RSSI(i), dup = -1;
    for (int k = 0; k < upNetN; k++) if (!strcmp(upNets[k], s.c_str())) dup = k;
    if (dup >= 0) { if (rssi > upNetRssi[dup]) upNetRssi[dup] = rssi; continue; }
    if (upNetN < UP_MAXNET) {
      strncpy(upNets[upNetN], s.c_str(), 33); upNets[upNetN][33] = 0;
      upNetRssi[upNetN] = rssi;
      upNetOpen[upNetN] = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
      upNetN++;
    }
  }
  WiFi.scanDelete();
  for (int a = 0; a < upNetN; a++)                                // sort, strongest first
    for (int b = a + 1; b < upNetN; b++)
      if (upNetRssi[b] > upNetRssi[a]) {
        char t[34]; memcpy(t, upNets[a], 34); memcpy(upNets[a], upNets[b], 34); memcpy(upNets[b], t, 34);
        int8_t r = upNetRssi[a]; upNetRssi[a] = upNetRssi[b]; upNetRssi[b] = r;
        bool o = upNetOpen[a]; upNetOpen[a] = upNetOpen[b]; upNetOpen[b] = o;
      }
}

// ---- WiFi modes
static void upApStop() {
  if (!upApMode) return;
  upDns.stop();
  WiFi.softAPdisconnect(true);
  upApMode = false;
}

static void upApStart() {                                         // own hotspot + captive portal for phone setup
  WiFi.disconnect();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(UP_AP_NAME, UP_AP_PASS);
  upDns.setErrorReplyCode(DNSReplyCode::NoError);
  upDns.start(53, "*", WiFi.softAPIP());                          // every name resolves to us, so phones open the setup page
  upApMode = true;
  strncpy(upUi.ip, WiFi.softAPIP().toString().c_str(), sizeof(upUi.ip) - 1);
  upScan();
  if (!upServerOn) { upServer.begin(); upServerOn = true; }
  upSet(UP_SETUP);
}

static void upStartJoin(const char *ssid, const char *pass) {
  upApStop();
  delay(100);
  WiFi.mode(WIFI_OFF);                                            // clean restart of the radio before joining
  delay(100);
  WiFi.mode(WIFI_STA);
  delay(100);
  WiFi.setHostname("pedalboard");
  WiFi.setSleep(false);                                           // faster, steadier uploads
  upReason = 0; upShown = 0;
  int bs = WiFi.begin(ssid, pass);
  Serial.printf("WiFi: joining \"%s\" (password %u chars), begin() returned %d\n", ssid, (unsigned)strlen(pass), bs);
  strncpy(upUi.ssid, ssid, sizeof(upUi.ssid) - 1); upUi.ssid[sizeof(upUi.ssid) - 1] = 0;
  if (!upServerOn) { upServer.begin(); upServerOn = true; }
  upJoinStart = millis();
  upSet(UP_JOINING);
}

static void upJoined() {
  Serial.printf("WiFi joined: free memory %u KB, largest block %u KB\n", (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMaxAllocHeap() / 1024));
  strncpy(upUi.ip, WiFi.localIP().toString().c_str(), sizeof(upUi.ip) - 1);
  MDNS.begin("pedalboard");                                       // also reachable as pedalboard.local
  upMdnsOn = true;
  if (upCredsPending) {                                           // remember a network only once it actually worked
    prefs.putString("wssid", upPendSsid);
    prefs.putString("wpass", upPendPass);
    upCredsPending = false;
  }
  upLostSince = 0;
  upMsg("");
  upSet(UP_READY);
}

// ---- web pages
static const char UP_HEAD[] = R"UPH(<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Yankello Effects Pedalboard</title><style>
*{box-sizing:border-box}body{margin:0;background:#0e0f11;color:#e8e8e8;font:15px/1.4 system-ui,sans-serif}
#w{max-width:520px;margin:0 auto;padding:14px 14px 28px}
.lg{text-align:center;margin:6px 0 4px}.lg img{width:100%;max-width:340px}
.vs{text-align:center;color:#8b9096;font-size:12px;margin-bottom:12px}
#tabs{display:flex;border-bottom:1px solid #2a2d31;margin-bottom:14px}
#tabs button{flex:1;background:none;border:0;border-bottom:2px solid transparent;color:#8b9096;padding:10px 2px;font-size:14px;border-radius:0}
#tabs button.on{color:#3ddc97;border-color:#3ddc97}
.pn{display:none}.pn.on{display:block}
.hint{color:#8b9096;font-size:12px;margin:0 0 10px}
.l{display:block;color:#8b9096;font-size:12px;margin:14px 0 5px}
input,select,button{font:inherit;font-size:15px;border-radius:8px;border:1px solid #2a2d31;background:#0e0f11;color:#e8e8e8;padding:9px 10px}
input[type=text],input[type=password],input[type=file],select{width:100%}
button{cursor:pointer}button.pri{background:#3ddc97;color:#04210f;border:0;font-weight:600}button.dng{color:#e24b4a;border-color:#5a2a2a}button.w{width:100%}
.row{display:flex;align-items:center;gap:8px;margin-bottom:6px}.row b{width:26px;text-align:right;color:#8b9096;font-weight:400;font-size:13px}.row i{width:38px;font-style:normal;color:#8b9096;font-size:11px}
.row input,.row select{flex:1;min-width:0}
.seg{display:flex;gap:6px;flex-wrap:wrap}.seg span{flex:1;min-width:44px;text-align:center;border:1px solid #2a2d31;color:#8b9096;border-radius:8px;padding:8px 4px;cursor:pointer;font-size:14px}.seg span.on{border-color:#3ddc97;color:#3ddc97}
.cr{margin-bottom:10px}.cr>span{display:block;font-size:13px;color:#8b9096;margin-bottom:4px}.cr>span b{color:#e6e8ea;font-weight:400}.cr.dim .sw{opacity:.45}.cr .sw{gap:7px}.cr .sw span{width:24px;height:24px}
.sw{display:flex;gap:9px;flex-wrap:wrap}.sw span{width:30px;height:30px;border-radius:50%;cursor:pointer}.sw span.on{outline:2px solid #fff;outline-offset:2px}
.card{background:#17191c;border:1px solid #2a2d31;border-radius:8px;padding:12px;margin-bottom:12px}
.bar{display:none;position:sticky;bottom:8px;justify-content:space-between;align-items:center;gap:8px;background:#17191c;border:1px solid #2a2d31;border-radius:8px;padding:10px 12px;margin-top:12px}.bar.on{display:flex}.bar span{color:#e0b341;font-size:13px}
details{border:1px solid #2a2d31;border-radius:8px;background:#17191c;margin-top:16px}summary{padding:12px;cursor:pointer}details>div{padding:0 12px 12px}
.chips{display:flex;flex-wrap:wrap;gap:5px}.chips span{min-width:34px;height:30px;line-height:28px;padding:0 8px;text-align:center;white-space:nowrap;border:1px solid #2a2d31;border-radius:6px;font-size:12px;color:#8b9096;cursor:pointer}
#msg{position:fixed;left:50%;bottom:18px;transform:translateX(-50%);background:#3ddc97;color:#04210f;padding:9px 16px;border-radius:8px;font-weight:600;display:none;max-width:90%}#msg.err{background:#e24b4a;color:#fff}
progress{width:100%;height:10px}
.ft{border-top:1px solid #2a2d31;margin-top:22px;padding-top:12px;display:flex;justify-content:space-between;align-items:center;gap:10px;color:#8b9096;font-size:12px}
</style></head><body><div id=w><p class=lg><img alt='Yankello Effects' src='data:image/png;base64,)UPH"
  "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"
  "53AAAAAElFTkSuQmCC"
  "'></p>";

static const char UP_APP[] = R"UPA(
<div class=vs id=vs></div>
<div id=tabs><button data-t=ch>Channels</button><button data-t=se>Settings</button><button data-t=ne>Network</button><button data-t=fw>Firmware</button></div>

<div class=pn id=p-ch>
<p class=hint>Name the pedal on each rack channel (up to 12 characters). Names show on the unit's screen.</p>
<div id=rows></div>
<div class=bar id=b-ch><span></span><div><button onclick="rv('ch')">Revert</button> <button class=pri onclick="sv('ch')">Save names</button></div></div>
<h3 class=l style="margin-top:22px">LED colors</h3>
<p class=hint>Uniform uses the ON color from Settings for every channel. Per channel lets each pedal light its own color. &quot;Default&quot; (the crossed swatch) follows the ON color.</p>
<div id=cmode></div><div id=crows></div>
<div class=bar id=b-cl><span></span><div><button onclick="rv('cl')">Revert</button> <button class=pri onclick="sv('cl')">Save colors</button></div></div>
</div>

<div class=pn id=p-se>
<p class=hint>The same options as the unit's menu. Tap Save to apply.</p>
<div id=set></div>
<div class=bar id=b-se><span></span><div><button onclick="rv('se')">Revert</button> <button class=pri onclick="sv('se')">Save settings</button></div></div>
<details id=d-as><summary>Switch to channel assignments</summary><div><p class=hint>Each row is a footswitch. Pick the channel it controls.</p><div id=asn></div>
<div class=bar id=b-as><span></span><div><button onclick="rv('as')">Revert</button> <button class=pri onclick="sv('as')">Save</button></div></div></div></details>
<details id=d-gr><summary>Exclusion groups</summary><div><p class=hint>Turning a channel on turns off the other channels in the same group.</p><div id=grp></div>
<div class=bar id=b-gr><span></span><div><button onclick="rv('gr')">Revert</button> <button class=pri onclick="sv('gr')">Save</button></div></div></div></details>
<details id=d-bk><summary>Backup and restore</summary><div><p class=hint>Save your names, colors, assignments, groups and settings to a file, or load one back. WiFi details are not included.</p>
<button class=w onclick=bk()>Download backup</button><label class=l>Restore from a backup file</label><input type=file id=rf accept='.json'><br><br><button class="pri w" onclick=rs()>Restore</button></div></details>
</div>

<div class=pn id=p-ne><div id=net></div></div>

<div class=pn id=p-fw>
<div class=card id=fwi></div>
<h3 class=l style="margin-top:6px">Update from GitHub</h3>
<p class=hint>The unit downloads the newest firmware itself. Stable is the released version, Dev is the test build. Needs your home network (Network tab).</p>
<div id=fwc></div><br>
<button class="pri w" onclick=gc()>Check for updates</button>
<div id=gh style="margin-top:12px"></div>
<h3 class=l style="margin-top:26px">Or upload a file</h3>
<p class=hint>Before exporting, in Arduino IDE choose Tools &rarr; Partition Scheme &rarr; <b>Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)</b>. Then Sketch &rarr; Export Compiled Binary and pick the one ending in .ino.bin. Do not power off during the upload.</p>
<input type=file id=f accept='.bin'><br><br>
<button class="pri w" onclick=up()>Upload and restart</button>
<p><progress id=pg value=0 max=100></progress></p><p class=hint id=us></p>
</div>

<div class=ft><span>Footswitches are paused while this page is open.</span><button onclick=ex()>Exit and restart</button></div>
<div id=msg></div>
<script>
var S,W,T='ch',NETS=[];
function $(i){return document.getElementById(i)}
function E(s){return String(s).replace(/[&<>"']/g,function(c){return '&#'+c.charCodeAt(0)+';'})}
function msg(t,bad){var m=$('msg');m.textContent=t;m.className=bad?'err':'';m.style.display='block';clearTimeout(msg.t);msg.t=setTimeout(function(){m.style.display='none'},2600)}
function post(u,o){var b=new URLSearchParams();for(var k in o)b.append(k,o[k]);return fetch(u,{method:'POST',body:b}).then(function(r){return r.text()})}
function cp(x){return JSON.parse(JSON.stringify(x))}
function base(){return{ch:S.names,se:{mode:S.mode,bright:S.bright,on:S.on,ic:S.ic,glow:S.glow,midi:S.midi,theme:S.theme,tuner:S.tuner},as:S.sw,gr:S.gr.concat(S.gn),cl:[S.cm].concat(S.cc)}}
function cnt(k){var a=base()[k],b=W[k],n=0,x;if(k=='se'){for(x in a)if(a[x]!=b[x])n++}else for(x=0;x<a.length;x++)if(a[x]!=b[x])n++;return n}
function bar(k){var n=cnt(k),b=$('b-'+k);b.className='bar'+(n?' on':'');b.querySelector('span').textContent=n+' unsaved change'+(n>1?'s':'')}
function hx(c){return '#'+c}
function dCh(){var h='';for(var i=0;i<24;i++)h+='<div class=row><b>'+(i+1)+'</b><input type=text maxlength=12 data-i='+i+' value="'+E(W.ch[i])+'" placeholder="Empty" autocomplete=off><i id=c'+i+'>'+W.ch[i].length+'/12</i></div>';$('rows').innerHTML=h;bar('ch')}
function sg(k,lab,val,cur){var h='<div class=seg data-k='+k+'>';for(var i=0;i<lab.length;i++)h+='<span data-v='+val[i]+(val[i]==cur?' class=on':'')+'>'+lab[i]+'</span>';return h+'</div>'}
function sc(k,cur){var h='<div class=sw data-k='+k+'>';for(var i=0;i<S.pal.length;i++)h+='<span data-v='+i+(i==cur?' class=on':'')+' style="background:'+hx(S.pal[i][1])+'" title="'+S.pal[i][0]+'"></span>';return h+'</div>'}
function nm(s){return s.charAt(0)+s.slice(1).toLowerCase()}
function dCl(){var h=sg('cm',['Uniform','Per channel'],[0,1],W.cl[0]),i,j,pe=W.cl[0]!=1;
$('cmode').innerHTML=h;h='';
for(i=0;i<24;i++){h+='<div class=cr'+(pe?' dim':'')+'><span><b>'+(i+1)+'</b> '+E(W.ch[i]||'')+'</span><div class=sw data-i='+i+'><span data-v=-1'+(W.cl[i+1]<0?' class=on':'')+' style="background:repeating-linear-gradient(45deg,#555,#555 3px,#222 3px,#222 6px)" title="Default"></span>';
for(j=0;j<S.pal.length;j++)h+='<span data-v='+j+(W.cl[i+1]==j?' class=on':'')+' style="background:'+hx(S.pal[j][1])+'" title="'+S.pal[j][0]+'"></span>';
h+='</div></div>'}
$('crows').innerHTML=h;bar('cl')}
function dSe(){var s=W.se,h='',b=[],bv=[],m=[0],mv=['Any'],i;
for(i=1;i<=S.nb;i++){b.push(i);bv.push(i)}
h+='<label class=l>Footswitch mode</label>'+sg('mode',['1 to 1','Custom'],[0,1],s.mode);
h+='<label class=l>Brightness</label>'+sg('bright',b,bv,s.bright);
h+='<label class=l>ON color: '+nm(S.pal[s.on][0])+'</label>'+sc('on',s.on);
h+='<label class=l>Idle color: '+nm(S.pal[s.ic][0])+'</label>'+sc('ic',s.ic);
var gl=[],gv=[];for(i=0;i<S.gl.length;i++){gl.push(nm(S.gl[i]));gv.push(i)}
h+='<label class=l>Idle glow</label>'+sg('glow',gl,gv,s.glow);
h+='<label class=l>MIDI channel</label><select data-k=midi><option value=0'+(s.midi==0?' selected':'')+'>Any</option>';
for(i=1;i<=16;i++)h+='<option value='+i+(s.midi==i?' selected':'')+'>'+i+'</option>';
h+='</select><label class=l>Theme</label>'+sg('theme',['Default','UFO','Tube Amp','Aurora'],[1,0,2,3],s.theme);
h+='<label class=l>Tuner channel</label><p class=hint>Left out of the CHAIN page. While it is on, the pedals that are on pulse.</p><select data-k=tuner><option value=0'+(s.tuner==0?' selected':'')+'>None</option>';
for(i=1;i<=24;i++)h+='<option value='+i+(s.tuner==i?' selected':'')+'>'+i+(W.ch[i-1]?' - '+E(W.ch[i-1]):'')+'</option>';
h+='</select>';
$('set').innerHTML=h;bar('se')}
function dAs(){var c=W.se.mode==1,h=c?'':'<p class=hint style="color:#e0b341">Assignments apply in Custom mode. Pick Custom above and save the settings first.</p>',i,j;
for(i=0;i<24;i++){h+='<div class=row><b>'+(i+1)+'</b><select data-i='+i+(c?'':' disabled')+'><option value=0>Not assigned</option>';
for(j=1;j<=24;j++)h+='<option value='+j+(W.as[i]==j?' selected':'')+'>'+j+(W.ch[j-1]?' - '+E(W.ch[j-1]):'')+'</option>';
h+='</select></div>'}
$('asn').innerHTML=h;bar('as')}
function dGr(){var h='',g,c;
for(g=0;g<6;g++){var col=hx(S.gc[g]);
h+='<label class=l style="margin-top:'+(g?12:0)+'px">Group '+(g+1)+' <span style="color:'+col+'">&#9679;</span></label><input type=text maxlength=12 data-gn='+g+' value="'+E(W.gr[6+g])+'" placeholder="Name (shows on the CHAIN page)" autocomplete=off><div class=chips data-g='+g+'>';
for(c=0;c<24;c++){var on=(W.gr[g]>>c)&1;h+='<span data-c='+c+' '+(on?' style="background:'+col+';border-color:'+col+';color:#000"':'')+'>'+(W.ch[c]?E(W.ch[c]):(c+1))+'</span>'}
h+='</div>'}
$('grp').innerHTML=h;bar('gr')}
function dNe(){var s=S,h='<div class=card><div style="display:flex;justify-content:space-between;gap:8px"><span style="font-size:16px">'+(s.ap?'Setup hotspot':E(s.ssid||'-'))+'</span><span style="font-size:12px;color:'+(s.ap?'#e0b341':'#3ddc97')+'">'+(s.ap?'Not on your network':'Connected')+'</span></div><div class=hint style="margin:4px 0 0">'+E(s.ip)+(s.rssi?' &middot; signal '+s.rssi+' dBm':'')+'</div></div>';
if(s.ap)h+='<p class=hint>Pick your home network and type its password. The unit saves it and joins it.</p>';
h+='<button class=w onclick=ln(1)>Scan for networks</button><label class=l>Network</label><select id=ss>';
for(var i=0;i<NETS.length;i++)h+='<option value="'+E(NETS[i].s)+'">'+E(NETS[i].s)+' ('+NETS[i].r+' dBm)'+(NETS[i].o?'':' *')+'</option>';
h+='</select><label class=l>or type a name (hidden network)</label><input type=text id=mn autocomplete=off><label class=l>Password</label><input type=password id=pw autocomplete=off>';
h+='<p class=hint><label><input type=checkbox onclick="$(\'pw\').type=this.checked?\'text\':\'password\'"> Show password</label></p><button class="pri w" onclick=sn()>Save and connect</button>';
if(s.saved)h+='<button class="dng w" style="margin-top:14px" onclick=fg()>Forget saved network</button>';
$('net').innerHTML=h}
function dFw(){$('fwi').innerHTML='Running <b style="color:#3ddc97">v'+E(S.ver)+'</b> &middot; '+S.fw+' KB of '+S.slot+' KB used';$('fwc').innerHTML=sg('chan',['Stable','Dev'],[0,1],S.chan)}
function gc(){var g=$('gh');g.innerHTML='<p class=hint>Checking GitHub...</p>';fetch('/api/fwcheck').then(function(r){return r.json()}).then(function(j){
if(!j.ok){g.innerHTML='<p class=hint style="color:#e0b341">'+E(j.err)+'</p>';return}
if(j.kind==0){g.innerHTML='<div class=card>You are up to date: <b>v'+E(j.cur)+'</b></div>';return}
var w=['','Update','Downgrade','Switch'][j.kind];
g.innerHTML='<div class=card>Running <b>v'+E(j.cur)+'</b><br>Available on '+(j.ch?'Dev':'Stable')+': <b style="color:#3ddc97">v'+E(j.nw)+'</b> ('+j.kb+' KB)</div><button class="pri w" onclick=gi()>'+w+' to v'+E(j.nw)+'</button>'}).catch(function(){g.innerHTML='<p class=hint>Connection lost</p>'})}
function gi(){if(!confirm('Install this firmware? The unit restarts and installs it on its own screen, then restarts again (about a minute). Do not power it off.'))return;post('/api/fwinstall',{}).then(function(t){if(t.indexOf('OK')!=0){msg(t,1);return}$('gh').innerHTML='<div class=card><b>The unit is restarting to install the update.</b><br>Watch its screen: it connects, downloads and restarts by itself. This page stops responding meanwhile. Reload it in a minute or two.</div>'}).catch(function(){msg('Connection lost',1)})}
function draw(){$('vs').textContent='Pedalboard v'+S.ver;dCh();dCl();dSe();dAs();dGr();dNe();dFw()}
function show(t){T=t;var p=document.querySelectorAll('.pn'),b=document.querySelectorAll('#tabs button'),i;
for(i=0;i<p.length;i++)p[i].className='pn'+(p[i].id=='p-'+t?' on':'');
for(i=0;i<b.length;i++)b[i].className=b[i].getAttribute('data-t')==t?'on':'';
if(t=='se'){dAs();dGr()}if(t=='ne')ln(0)}
function ln(sc){if(sc)msg('Scanning... this takes a few seconds');fetch('/api/nets'+(sc?'?scan=1':'')).then(function(r){return r.json()}).then(function(j){NETS=j.n;var a=$('mn')?$('mn').value:'',p=$('pw')?$('pw').value:'';dNe();$('mn').value=a;$('pw').value=p;if(sc)msg(NETS.length+' networks found')}).catch(function(){msg('Scan failed',1)})}
function load(keys){return fetch('/api/state').then(function(r){return r.json()}).then(function(s){S=s;var b=base();if(!W)W=cp(b);else(keys||['ch','se','as','gr','cl']).forEach(function(k){W[k]=cp(b[k])});draw()})}
function sv(k){var o={},u,i;
if(k=='ch'){u='/api/names';for(i=0;i<24;i++)o['n'+i]=W.ch[i]}
else if(k=='cl'){u='/api/colors';o.cm=W.cl[0];for(i=0;i<24;i++)o['c'+i]=W.cl[i+1]}
else if(k=='se'){u='/api/settings';for(i in W.se)o[i]=W.se[i]}
else if(k=='as'){u='/api/assign';for(i=0;i<24;i++)o['s'+i]=W.as[i]}
else{u='/api/groups';for(i=0;i<6;i++){o['g'+i]=W.gr[i];o['gn'+i]=W.gr[6+i]}}
post(u,o).then(function(t){if(t.indexOf('OK')==0){msg('Saved');return load([k])}msg(t,1)}).catch(function(){msg('Connection lost',1)})}
function bk(){var o={app:'pedalboard',ver:S.ver,se:{mode:S.mode,bright:S.bright,on:S.on,ic:S.ic,glow:S.glow,midi:S.midi,theme:S.theme,tuner:S.tuner},names:S.names,sw:S.sw,gr:S.gr,gn:S.gn,cm:S.cm,cc:S.cc};var b=new Blob([JSON.stringify(o)],{type:'application/json'}),a=document.createElement('a');a.href=URL.createObjectURL(b);a.download='pedalboard-backup.json';document.body.appendChild(a);a.click();document.body.removeChild(a);msg('Backup downloaded')}
function rs(){var f=$('rf').files[0];if(!f){msg('Choose a backup file first',1);return}
var r=new FileReader();r.onload=function(){var o,i;try{o=JSON.parse(r.result)}catch(e){msg('Not a valid backup file',1);return}
if(!o||o.app!='pedalboard'||!o.se||!o.names||o.names.length!=24||!o.sw||o.sw.length!=24||!o.gr||o.gr.length!=6||!o.cc||o.cc.length!=24){msg('Not a Pedalboard backup',1);return}
if(!confirm('Replace the unit\'s current names, colors, assignments, groups and settings with this backup?'))return;
var a={},b={},c={},d={},e={};for(i in o.se)a[i]=o.se[i];for(i=0;i<24;i++){b['s'+i]=o.sw[i];c['n'+i]=o.names[i];e['c'+i]=o.cc[i]}for(i=0;i<6;i++){d['g'+i]=o.gr[i];if(o.gn&&o.gn.length==6)d['gn'+i]=o.gn[i]}e.cm=o.cm;
post('/api/settings',a).then(function(){return post('/api/assign',b)}).then(function(){return post('/api/groups',d)}).then(function(){return post('/api/names',c)}).then(function(){return post('/api/colors',e)}).then(function(){msg('Restored');return load(['ch','se','as','gr','cl'])}).catch(function(){msg('Restore failed',1)})};r.readAsText(f)}
function rv(k){W[k]=cp(base()[k]);draw()}
function sn(){var s=$('mn').value||$('ss').value,p=$('pw').value;if(!s){msg('Pick or type a network',1);return}
post('/save',{ssid:s,pass:p}).then(function(t){if(t.indexOf('OK')==0)$('net').innerHTML='<div class=card><b>Connecting...</b><p class=hint>The unit is joining your network. If you were connected to Pedalboard-Setup, your phone will leave it. The unit\'s screen shows its new address when it is ready.</p></div>';else msg(t,1)}).catch(function(){$('net').innerHTML='<div class=card><b>Connecting...</b><p class=hint>The unit is joining your network. Check its screen for the new address.</p></div>'})}
function fg(){if(!confirm('Forget the saved network? The unit goes back to its Pedalboard-Setup hotspot.'))return;post('/forget',{}).then(function(){$('net').innerHTML='<div class=card><b>Network forgotten</b><p class=hint>Join the Pedalboard-Setup WiFi (password: pedalboard) and open 192.168.4.1.</p></div>'}).catch(function(){})}
function ex(){if(!confirm('Leave WiFi mode and restart the unit?'))return;post('/exit',{}).catch(function(){});$('w').innerHTML='<p class=vs style="margin-top:40px">The unit is restarting. You can close this page.</p>'}
function up(){var f=$('f').files[0];if(!f){msg('Choose a .bin file first',1);return}
var x=new XMLHttpRequest();x.open('POST','/update?size='+f.size);x.upload.onprogress=function(e){if(e.lengthComputable)$('pg').value=100*e.loaded/e.total};
x.onload=function(){$('us').textContent=x.responseText.indexOf('OK')==0?'Done. The unit is restarting into normal mode.':x.responseText};
x.onerror=function(){$('us').textContent='Connection lost (the unit may be restarting).'};
var d=new FormData();d.append('firmware',f);$('us').textContent='Uploading...';x.send(d)}
document.getElementById('tabs').onclick=function(e){var t=e.target.getAttribute('data-t');if(t)show(t)};
$('rows').oninput=function(e){var t=e.target,i=+t.getAttribute('data-i'),v=t.value.toUpperCase().replace(/[^A-Z0-9 \-&.+\/#!'():]/g,'').slice(0,12);if(v!=t.value)t.value=v;W.ch[i]=v;$('c'+i).textContent=v.length+'/12';bar('ch')};
$('cmode').onclick=function(e){var t=e.target;if(!t.hasAttribute('data-v'))return;W.cl[0]=+t.getAttribute('data-v');dCl()};
$('crows').onclick=function(e){var t=e.target,p=t.parentNode;if(!t.hasAttribute('data-v')||!p.hasAttribute('data-i'))return;W.cl[+p.getAttribute('data-i')+1]=+t.getAttribute('data-v');W.cl[0]=1;dCl()};
$('set').onclick=function(e){var t=e.target,p=t.parentNode;if(!t.hasAttribute('data-v')||!p.hasAttribute('data-k'))return;W.se[p.getAttribute('data-k')]=+t.getAttribute('data-v');dSe()};
$('set').onchange=function(e){var k=e.target.getAttribute('data-k');if(k=='midi'||k=='tuner'){W.se[k]=+e.target.value;bar('se')}};
$('grp').oninput=function(e){var t=e.target;if(!t.hasAttribute('data-gn'))return;var v=t.value.toUpperCase().replace(/[^A-Z0-9 \-&.+\/#!'():]/g,'').slice(0,12);if(v!=t.value)t.value=v;W.gr[6+(+t.getAttribute('data-gn'))]=v;bar('gr')};
$('asn').onchange=function(e){W.as[+e.target.getAttribute('data-i')]=+e.target.value;bar('as')};
$('grp').onclick=function(e){var t=e.target,p=t.parentNode;if(!t.hasAttribute('data-c'))return;W.gr[+p.getAttribute('data-g')]^=1<<+t.getAttribute('data-c');dGr()};
$('fwc').onclick=function(e){var t=e.target;if(!t.hasAttribute('data-v'))return;var v=+t.getAttribute('data-v');post('/api/fwchan',{c:v}).then(function(){S.chan=v;dFw();$('gh').innerHTML=''}).catch(function(){msg('Connection lost',1)})};
load().then(function(){var h=location.hash.slice(1);show(S.ap?'ne':(/^(ch|se|ne|fw)$/.test(h)?h:'ch'))}).catch(function(){msg('Could not load the unit state',1)});
</script></div></body></html>
)UPA";

// ---- web page + the little API it talks to
// The page only changes with the firmware, so the browser may keep it: it is tagged with this build (version + build
// time) and the browser asks "still this one?" each time. The answer is then a few bytes instead of 23 KB, which is
// what held the unit up while the page loaded. A new build has a new tag, so the browser never shows a stale page.
static const char *upEtag() {
  static char e[48] = "";
  if (!e[0]) {
    snprintf(e, sizeof(e), "\"%s-%s-%s\"", FW_VERSION, __DATE__, __TIME__);
    for (char *p = e; *p; p++) if (*p == ' ') *p = '_';
  }
  return e;
}

static void upSendApp() {                                         // sent in pieces: one 43 KB String would need a free block that low memory can't give
  upServer.sendHeader("Cache-Control", "no-cache");               // keep it, but check with the unit before using it
  upServer.sendHeader("ETag", upEtag());
  if (upServer.header("If-None-Match") == upEtag()) { upServer.send(304, "text/html", ""); return; }
  upServer.setContentLength(CONTENT_LENGTH_UNKNOWN);
  upServer.send(200, "text/html", "");
  upServer.sendContent_P(UP_HEAD);
  upServer.sendContent_P(UP_APP);
  upServer.sendContent("");                                       // ends the chunked reply
}

static void upRedirect(const char *to) { upServer.sendHeader("Location", to); upServer.send(302, "text/plain", ""); }

static void upHandleNotFound() {                                  // captive portal: any other address goes to the setup page
  if (upApMode) upRedirect("http://192.168.4.1/wifi");
  else upServer.send(404, "text/plain", "Not found");
}

static void upJs(const char *s, String &o) {                      // JSON string body: escape quotes and backslashes
  for (; *s; s++) {
    unsigned char c = *s;
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c >= 32) o += (char)c;
  }
}

static void upHandleState() {
  String o;
  o.reserve(3000);
  char tmp[40];
  char saved[34] = "";
  prefs.getString("wssid", saved, sizeof(saved));
  bool sta = !upApMode && WiFi.status() == WL_CONNECTED;
  o += "{\"ver\":\"" FW_VERSION "\",\"ap\":"; o += upApMode ? "1" : "0";
  o += ",\"saved\":"; o += saved[0] ? "1" : "0";
  o += ",\"ssid\":\""; upJs(sta ? WiFi.SSID().c_str() : saved, o); o += "\"";
  o += ",\"ip\":\""; upJs(upUi.ip, o); o += "\"";
  snprintf(tmp, sizeof(tmp), ",\"rssi\":%d", sta ? (int)WiFi.RSSI() : 0); o += tmp;
  snprintf(tmp, sizeof(tmp), ",\"fw\":%u,\"slot\":%u", (unsigned)(ESP.getSketchSize() / 1024), (unsigned)(ESP.getFreeSketchSpace() / 1024)); o += tmp;
  snprintf(tmp, sizeof(tmp), ",\"mode\":%d,\"bright\":%d,\"nb\":%d", (int)cfg.mode, (int)brightLevel(cfg.brightness), (int)N_BRIGHT); o += tmp;
  snprintf(tmp, sizeof(tmp), ",\"on\":%d,\"ic\":%d,\"glow\":%d", (int)cfg.onColor, (int)cfg.idleColor, (int)(cfg.idleGlow & 3)); o += tmp;
  snprintf(tmp, sizeof(tmp), ",\"midi\":%d,\"theme\":%d,\"chan\":%d", (int)cfg.midiCh, (int)cfg.theme, (int)ghChannel()); o += tmp;
  o += ",\"pal\":[";
  for (int i = 0; i < N_PAL; i++) {
    snprintf(tmp, sizeof(tmp), "%s[\"%s\",\"%02X%02X%02X\"]", i ? "," : "", PAL_NAME[i], PAL_RGB[i][0], PAL_RGB[i][1], PAL_RGB[i][2]);
    o += tmp;
  }
  o += "],\"gl\":[";
  for (int i = 0; i < 4; i++) { o += i ? ",\"" : "\""; o += IDLE_NAME[i]; o += "\""; }
  o += "],\"gc\":[";
  for (int g = 0; g < NUM_GROUPS; g++) {
    snprintf(tmp, sizeof(tmp), "%s\"%02X%02X%02X\"", g ? "," : "", GRP_RGB[g][0], GRP_RGB[g][1], GRP_RGB[g][2]);
    o += tmp;
  }
  o += "],\"names\":[";
  for (int c = 0; c < NUM_CH; c++) { o += c ? ",\"" : "\""; upJs(chName[c], o); o += "\""; }
  o += "],\"cm\":"; o += colMode ? "1" : "0";
  o += ",\"cc\":[";
  for (int c = 0; c < NUM_CH; c++) { snprintf(tmp, sizeof(tmp), "%s%d", c ? "," : "", chCol[c] < N_PAL ? (int)chCol[c] : -1); o += tmp; }
  o += "],\"sw\":[";
  for (int i = 0; i < NUM_SW; i++) { snprintf(tmp, sizeof(tmp), "%s%d", i ? "," : "", cfg.swToCh[i] < NUM_CH ? cfg.swToCh[i] + 1 : 0); o += tmp; }
  o += "],\"gr\":[";
  for (int g = 0; g < NUM_GROUPS; g++) { snprintf(tmp, sizeof(tmp), "%s%lu", g ? "," : "", (unsigned long)cfg.groups[g]); o += tmp; }
  o += "],\"gn\":[";
  for (int g = 0; g < NUM_GROUPS; g++) { o += g ? ",\"" : "\""; upJs(grpName[g], o); o += "\""; }
  snprintf(tmp, sizeof(tmp), "],\"tuner\":%d}", (int)tunerCh); o += tmp;
  upServer.sendHeader("Cache-Control", "no-store");
  upServer.send(200, "application/json", o);
}

static void upHandleNets() {
  if (upServer.hasArg("scan")) upScan();
  String o = "{\"n\":[";
  for (int i = 0; i < upNetN; i++) {
    char tmp[24];
    if (i) o += ",";
    o += "{\"s\":\""; upJs(upNets[i], o);
    snprintf(tmp, sizeof(tmp), "\",\"r\":%d,\"o\":%d}", (int)upNetRssi[i], upNetOpen[i] ? 0 : 1);
    o += tmp;
  }
  o += "]}";
  upServer.send(200, "application/json", o);
}

static void upDone() { upBump(); upServer.send(200, "text/plain", "OK"); }

static void upHandleNames() {
  for (int i = 0; i < NUM_CH; i++) {
    char key[8]; snprintf(key, sizeof(key), "n%d", i);
    if (upServer.hasArg(key)) cleanName(chName[i], upServer.arg(key).c_str());
  }
  saveNames();
  upDone();
}

static void upHandleColors() {
  if (upServer.hasArg("cm")) colMode = (upServer.arg("cm").toInt() == 1) ? 1 : 0;
  for (int i = 0; i < NUM_CH; i++) {
    char key[8]; snprintf(key, sizeof(key), "c%d", i);
    if (!upServer.hasArg(key)) continue;
    int v = upServer.arg(key).toInt();
    chCol[i] = (v >= 0 && v < N_PAL) ? (uint8_t)v : 255;
  }
  saveColors();
  frameValid = false;
  upDone();
}

static void upHandleSettings() {
  long v;
  if (upServer.hasArg("mode"))   cfg.mode = (upServer.arg("mode").toInt() == 1) ? MODE_CUSTOM : MODE_ONE_TO_ONE;
  if (upServer.hasArg("bright")) { v = upServer.arg("bright").toInt(); if (v >= 1 && v <= N_BRIGHT) cfg.brightness = BRIGHT_STEPS[v - 1]; }
  if (upServer.hasArg("on"))     { v = upServer.arg("on").toInt();     if (v >= 0 && v < N_PAL) cfg.onColor = (uint8_t)v; }
  if (upServer.hasArg("ic"))     { v = upServer.arg("ic").toInt();     if (v >= 0 && v < N_PAL) cfg.idleColor = (uint8_t)v; }
  if (upServer.hasArg("glow"))   { v = upServer.arg("glow").toInt();   if (v >= 0 && v <= 3) cfg.idleGlow = (uint8_t)v; }
  if (upServer.hasArg("midi"))   { v = upServer.arg("midi").toInt();   if (v >= 0 && v <= 16) cfg.midiCh = (uint8_t)v; }
  if (upServer.hasArg("theme"))  { v = upServer.arg("theme").toInt();  if (v >= 0 && v < N_THEMES) cfg.theme = (uint8_t)v; }
  if (upServer.hasArg("tuner"))  { v = upServer.arg("tuner").toInt();  if (v >= 0 && v <= NUM_CH) { tunerCh = (uint8_t)v; saveTuner(); } }
  saveConfig();
  applyBrightness();
  upDone();
}

static void upHandleAssign() {
  for (int i = 0; i < NUM_SW; i++) {
    char key[8]; snprintf(key, sizeof(key), "s%d", i);
    if (!upServer.hasArg(key)) continue;
    long v = upServer.arg(key).toInt();
    cfg.swToCh[i] = (v >= 1 && v <= NUM_CH) ? (uint8_t)(v - 1) : UNASSIGNED;
  }
  saveConfig();
  upDone();
}

static void upHandleGroups() {
  for (int g = 0; g < NUM_GROUPS; g++) {
    char key[8]; snprintf(key, sizeof(key), "g%d", g);
    if (upServer.hasArg(key)) cfg.groups[g] = (uint32_t)upServer.arg(key).toInt() & ((1UL << NUM_CH) - 1);
    snprintf(key, sizeof(key), "gn%d", g);
    if (upServer.hasArg(key)) cleanName(grpName[g], upServer.arg(key).c_str());
  }
  saveGroupNames();
  saveConfig();
  upDone();
}

static void upHandleSave() {
  String ssid = upServer.arg("ssid");
  String pass = upServer.arg("pass");
  if (!ssid.length() || ssid.length() > 32 || pass.length() > 63 || (pass.length() > 0 && pass.length() < 8)) {
    upServer.send(400, "text/plain", "Network name or password is not valid (a password must be 8 to 63 characters, or empty for an open network).");
    return;
  }
  strncpy(upPendSsid, ssid.c_str(), 33); upPendSsid[33] = 0;
  strncpy(upPendPass, pass.c_str(), 65); upPendPass[65] = 0;
  upJoinPending = true;
  upJoinAt = millis() + 1000;                                      // let this reply reach the phone first
  upServer.send(200, "text/plain", "OK");
}

static void upHandleForget() { upForgetAt = millis() + 800; upServer.send(200, "text/plain", "OK"); }
static void upHandleExit()   { upRestartAt = millis() + 800; upServer.send(200, "text/plain", "OK"); }

// ---- firmware upload
static void upUploadFailed(const char *why) {
  upUploadFail = true;
  Update.abort();
  upMsg(why);
}

static void upHandleUpload() {
  HTTPUpload &u = upServer.upload();
  if (u.status == UPLOAD_FILE_START) {
    upBytes = 0; upUploadFail = false; upUploadDone = false;
    upUi.kb = 0;
    long sz = upServer.arg("size").toInt();                       // the web page sends the file size so the screen can show a percentage
    upTotal = (sz > 0 && sz < 4L * 1024 * 1024) ? (uint32_t)sz : 0;
    upUi.totalKb = upTotal ? (upTotal + 1023) / 1024 : 0;
    upSet(UP_UPLOADING);
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) upUploadFailed("NOT ENOUGH SPACE FOR UPDATE");
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (upUploadFail) return;
    if (Update.write(u.buf, u.currentSize) != u.currentSize) { upUploadFailed("WRITE FAILED"); return; }
    upBytes += u.currentSize;
    upUi.kb = upBytes / 1024;
    if (millis() - upLastBump > 300) { upLastBump = millis(); upBump(); }
  } else if (u.status == UPLOAD_FILE_END) {
    if (upUploadFail) return;
    if (Update.end(true)) upUploadDone = true; else upUploadFailed("NOT A VALID FIRMWARE FILE");
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    upUploadFail = true;
    upMsg("UPLOAD INTERRUPTED");
  }
}

static void upHandleUpdateDone() {
  upServer.sendHeader("Connection", "close");
  if (upUploadDone && !upUploadFail) {
    upServer.send(200, "text/plain", "OK");
    upMsg("");
    upSet(UP_DONE);
    upRestartAt = millis() + 1500;
  } else {
    upServer.send(200, "text/plain", String("FAILED: ") + (upUi.msg[0] ? upUi.msg : "upload did not finish"));
    upSet(upApMode ? UP_SETUP : UP_READY);                        // stay in WiFi mode so you can try again
  }
}

// ---- request timing: which request held up the main loop, and how much of that was our handler (building + sending the
// reply) versus the web server receiving and parsing the request. The server clears uri() once handleClient() returns.
static char     upReqUri[40] = "";
static uint32_t upReqMs = 0;
typedef void (*UpHandler)();
static void upTimed(UpHandler h) {
  strncpy(upReqUri, upServer.uri().c_str(), sizeof(upReqUri) - 1); upReqUri[sizeof(upReqUri) - 1] = 0;
  uint32_t t0 = millis();
  h();
  upReqMs = millis() - t0;
}
#define UP_T(fn) []() { upTimed(fn); }

// ---- entry points used by the main sketch
static void updateBegin() {
  memset(&upUi, 0, sizeof(upUi));
  upRestartAt = 0; upForgetAt = 0; upJoinPending = false; upCredsPending = false; upLostSince = 0;
  ledTaskStart();
  static bool routes = false;
  if (!routes) {
    routes = true;
    upServer.on("/", UP_T(upSendApp));
    upServer.on("/wifi", UP_T(upSendApp));
    upServer.on("/fw", UP_T(upSendApp));
    upServer.on("/api/state", UP_T(upHandleState));
    upServer.on("/api/nets", UP_T(upHandleNets));
    upServer.on("/api/names", HTTP_POST, UP_T(upHandleNames));
    upServer.on("/api/settings", HTTP_POST, UP_T(upHandleSettings));
    upServer.on("/api/colors", HTTP_POST, UP_T(upHandleColors));
    upServer.on("/api/assign", HTTP_POST, UP_T(upHandleAssign));
    upServer.on("/api/groups", HTTP_POST, UP_T(upHandleGroups));
    upServer.on("/save", HTTP_POST, UP_T(upHandleSave));
    upServer.on("/forget", HTTP_POST, UP_T(upHandleForget));
    upServer.on("/exit", HTTP_POST, UP_T(upHandleExit));
    upServer.on("/update", HTTP_POST, UP_T(upHandleUpdateDone), upHandleUpload);
    upServer.on("/api/fwcheck", UP_T(ghWebCheck));
    upServer.on("/api/fwinstall", HTTP_POST, UP_T(ghWebInstall));
    upServer.on("/api/fwchan", HTTP_POST, UP_T(ghWebChannel));
    upServer.onNotFound(UP_T(upHandleNotFound));
    static const char *hdrs[] = {"If-None-Match"};                // the server only keeps request headers it is told to
    upServer.collectHeaders(hdrs, 1);
  }
  static bool evt = false;
  if (!evt) { evt = true; WiFi.onEvent(upWifiEvent, ARDUINO_EVENT_WIFI_STA_DISCONNECTED); }
  char ss[34] = "", pw[66] = "";
  prefs.getString("wssid", ss, sizeof(ss));
  prefs.getString("wpass", pw, sizeof(pw));
  if (ss[0]) upStartJoin(ss, pw); else upApStart();
}

static void updateForget() {                                      // hold-left: forget the saved network and go back to phone setup
  prefs.remove("wssid");
  prefs.remove("wpass");
  upApStart();
  upMsg("");
}

static void updateTick() {
  if (upApMode) upDns.processNextRequest();
  uint32_t hc0 = millis();
  upReqUri[0] = 0; upReqMs = 0;
  upServer.handleClient();
  uint32_t hcMs = millis() - hc0;
  if (hcMs > 300) {                                               // the web server held up the main loop (the LED task keeps the LEDs going)
    // A pause is only noted at the next LED redraw; one still going on now (no redraw since) counts too, or it would be
    // reported with the NEXT slow request instead (seen on the real board: 2.7 s and 14 ms alternating, every check paused).
    uint32_t gap = ledMaxGap, last = ledLastMs, nowMs = millis();
    if (last && nowMs - last > gap) gap = nowMs - last;
    Serial.printf("WebServer: a request took %u ms (%s %s: reply %u ms, receiving %u ms), LEDs longest pause %u ms, free memory %u KB, largest block %u KB\n",
                  (unsigned)hcMs, upServer.method() == HTTP_POST ? "POST" : "GET", upReqUri[0] ? upReqUri : "?",
                  (unsigned)upReqMs, (unsigned)(hcMs - upReqMs), (unsigned)gap, (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getMaxAllocHeap() / 1024));
    ledMaxGap = 0;
    if (last) ledLastMs = nowMs;                                  // what was just reported is not counted again
  }
  uint32_t now = millis();
  if (upForgetAt && (int32_t)(now - upForgetAt) >= 0) { upForgetAt = 0; updateForget(); now = millis(); }
  if (upJoinPending && (int32_t)(now - upJoinAt) >= 0) {
    upJoinPending = false;
    upCredsPending = true;
    upStartJoin(upPendSsid, upPendPass);
    now = millis();                                               // upStartJoin takes a few hundred ms
  }
  if (upUi.state == UP_JOINING) {
    if (WiFi.status() == WL_CONNECTED) upJoined();
    else {
      static uint32_t lastLog = 0;
      if (now - lastLog > 2000) { lastLog = now; Serial.printf("WiFi: status %d, reason %u\n", (int)WiFi.status(), (unsigned)upReason); }
      if (upReason != upShown) {                                    // show why it is failing while it keeps retrying
        upShown = upReason;
        Serial.printf("WiFi disconnect reason: %u\n", (unsigned)upShown);
        const char *t = upReasonText(upShown);
        if (t[0]) upMsg(t);
      }
      if ((int32_t)(now - upJoinStart) > UP_JOIN_TIMEOUT) {
        uint16_t r = upReason;
        int st = (int)WiFi.status();
        char m[44];
        const char *t = upReasonText(r);
        if (!t[0]) {                                              // no disconnect reason arrived: fall back to the status code
          if (st == WL_NO_SSID_AVAIL) t = "NETWORK NOT FOUND";
          else if (st == WL_CONNECT_FAILED) t = "WRONG PASSWORD / SECURITY";
        }
        if (t[0]) snprintf(m, sizeof(m), "COULDN'T JOIN - %s", t);
        else      snprintf(m, sizeof(m), "COULDN'T JOIN (CODE %u, STATUS %d)", (unsigned)r, st);
        WiFi.disconnect();
        upCredsPending = false;
        upApStart();
        upMsg(m);
      }
    }
  } else if (upUi.state == UP_READY) {
    if (WiFi.status() != WL_CONNECTED) {
      if (!upLostSince) upLostSince = now;
      else if (now - upLostSince > 20000) {                       // router went away: try again
        char ss[34] = "", pw[66] = "";
        prefs.getString("wssid", ss, sizeof(ss));
        prefs.getString("wpass", pw, sizeof(pw));
        upLostSince = 0;
        if (ss[0]) upStartJoin(ss, pw);
      }
    } else upLostSince = 0;
  }
  now = millis();
  if (upRestartAt && (int32_t)(now - upRestartAt) >= 0) ESP.restart();
}
