/*
  ESP32-S3 live camera web UI (Arduino version) - OV5640 / Freenove N16R8
  Pins taken from the ESPHome config (OV2640 on Freenove-style ESP32-S3 CAM).

  Arduino IDE settings:
    Board: "ESP32S3 Dev Module"   (esp32 core 3.x)
    PSRAM: "OPI PSRAM"            (use "QSPI PSRAM" if boot fails)
    Flash size: 16MB, Partition: pick a scheme with 2 OTA slots;
                use "16M Flash (3MB APP/9.9MB FATFS)" (app3M_fat9M_16MB) - has 2 OTA slots
    OTA: Arduino IDE network port "esp32s3-cam" (no password, LAN only)
    USB CDC On Boot: Enabled (for Serial over USB)

  Endpoints:
    http://<ip>/            web UI (live view + controls)
    http://<ip>/capture     single JPEG
    http://<ip>/status      JSON (rssi, heap, temp, settings)
    http://<ip>/control?var=framesize&val=8   change a setting
    http://<ip>:81/stream   MJPEG stream
*/
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <DNSServer.h>
#include <Update.h>
#include "esp_ota_ops.h"
#include "esp_camera.h"
#include "esp_http_server.h"
#include "secrets.h"

// ---- Camera pins (from YAML) ----
#define PWDN_GPIO_NUM  -1
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM  15
#define SIOD_GPIO_NUM  4
#define SIOC_GPIO_NUM  5
#define Y2_GPIO_NUM    11   // D0
#define Y3_GPIO_NUM    9    // D1
#define Y4_GPIO_NUM    8    // D2
#define Y5_GPIO_NUM    10   // D3
#define Y6_GPIO_NUM    12   // D4
#define Y7_GPIO_NUM    18   // D5
#define Y8_GPIO_NUM    17   // D6
#define Y9_GPIO_NUM    16   // D7
#define VSYNC_GPIO_NUM 6
#define HREF_GPIO_NUM  7
#define PCLK_GPIO_NUM  13

// Dropdown values in the web UI must match this core's framesize_t enum
static_assert(FRAMESIZE_QVGA==6 && FRAMESIZE_VGA==10 && FRAMESIZE_SVGA==11 && FRAMESIZE_XGA==12 &&
              FRAMESIZE_HD==13 && FRAMESIZE_SXGA==14 && FRAMESIZE_UXGA==15 && FRAMESIZE_FHD==16 &&
              FRAMESIZE_QXGA==19 && FRAMESIZE_QHD==20 && FRAMESIZE_QSXGA==23 && FRAMESIZE_5MP==24,
              "framesize_t changed: update <option> values in INDEX_HTML");

#define FW_VERSION "1.0.0"
static String g_ssid, g_pass, g_host;
static bool g_apMode = false, g_netUp = false;
static uint32_t g_rebootAt = 0;
static DNSServer g_dns;
static Preferences prefs;
static httpd_handle_t ui_httpd = NULL, stream_httpd = NULL;

#define PART_BOUNDARY "123456789000000000000987654321"
static const char *STREAM_CT = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char *STREAM_BOUNDARY = "\r\n--" PART_BOUNDARY "\r\n";
static const char *STREAM_PART = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="color-scheme" content="light dark">
<title>ESP32-S3 Cam</title>
<style>
:root{--bg:#e9e9ee;--win:rgba(255,255,255,.72);--card:rgba(255,255,255,.65);--sep:rgba(0,0,0,.1);
--fg:#1d1d1f;--mut:#6e6e73;--ac:#007aff;--ctl:rgba(120,120,128,.16);--sh:0 20px 50px rgba(0,0,0,.18),0 0 0 .5px rgba(0,0,0,.2)}
@media(prefers-color-scheme:dark){:root{--bg:#1a1a1d;--win:rgba(44,44,48,.72);--card:rgba(60,60,66,.6);--sep:rgba(255,255,255,.12);
--fg:#f5f5f7;--mut:#98989f;--ac:#0a84ff;--ctl:rgba(120,120,128,.32);--sh:0 20px 50px rgba(0,0,0,.6),0 0 0 .5px rgba(255,255,255,.15)}}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0;min-height:100vh;padding:24px 16px;color:var(--fg);
font:13px/1.4 -apple-system,BlinkMacSystemFont,"SF Pro Text","Helvetica Neue",system-ui,sans-serif;
background:radial-gradient(1200px 700px at 15% -10%,#7aa7ff55,transparent),radial-gradient(900px 600px at 95% 110%,#c58bff55,transparent),var(--bg)}
.win{max-width:960px;margin:auto;border-radius:12px;background:var(--win);box-shadow:var(--sh);overflow:hidden;
-webkit-backdrop-filter:saturate(180%) blur(30px);backdrop-filter:saturate(180%) blur(30px)}
.tb{display:flex;align-items:center;gap:8px;padding:12px 14px;border-bottom:1px solid var(--sep)}
.dots{display:flex;gap:8px}.dots i{width:12px;height:12px;border-radius:50%;display:block}
.dots i:nth-child(1){background:#ff5f57}.dots i:nth-child(2){background:#febc2e}.dots i:nth-child(3){background:#28c840}
.tt{flex:1;text-align:center;font-weight:600;font-size:13px;margin-right:52px}
.gear{color:var(--mut);text-decoration:none;font-size:18px;line-height:1;margin-left:4px}.gear:hover{color:var(--fg)}
.live{display:inline-flex;align-items:center;gap:6px;font-weight:500;color:var(--mut);font-size:12px}
.live b{width:8px;height:8px;border-radius:50%;background:#ff9f0a;display:block}
.live.on b{background:#30d158;box-shadow:0 0 6px #30d158}
.main{padding:16px;display:grid;gap:16px;grid-template-columns:1fr}
@media(min-width:820px){.main{grid-template-columns:1fr 300px}}
.vw{position:relative;background:#000;border-radius:10px;overflow:hidden;aspect-ratio:4/3;box-shadow:0 0 0 .5px var(--sep)}
#v{width:100%;height:100%;object-fit:contain;display:block}
.tools{display:flex;gap:8px;flex-wrap:wrap;margin-top:12px}
button,select{font:inherit;color:var(--fg);background:var(--ctl);border:0;border-radius:7px;padding:6px 12px;cursor:pointer;transition:filter .15s}
button:hover,select:hover{filter:brightness(.94)}button:active{filter:brightness(.85)}
button.p{background:var(--ac);color:#fff;font-weight:500}
select{appearance:none;-webkit-appearance:none;padding-right:26px;
background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='10' height='6'%3E%3Cpath d='M1 1l4 4 4-4' fill='none' stroke='%23888' stroke-width='1.6' stroke-linecap='round'/%3E%3C/svg%3E");
background-repeat:no-repeat;background-position:right 9px center}
.card{background:var(--card);border-radius:10px;padding:4px 14px;box-shadow:0 0 0 .5px var(--sep);margin-bottom:12px}
.card h2{font-size:11px;font-weight:600;text-transform:uppercase;letter-spacing:.04em;color:var(--mut);margin:12px 0 4px}
.r{display:flex;align-items:center;gap:10px;padding:9px 0;border-top:1px solid var(--sep)}
.r:first-of-type{border-top:0}.r span{flex:0 0 78px}.r em{font-style:normal;color:var(--mut);min-width:28px;text-align:right;font-variant-numeric:tabular-nums}
input[type=range]{flex:1;-webkit-appearance:none;appearance:none;height:4px;border-radius:2px;background:var(--ctl);outline:0}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:20px;height:20px;border-radius:50%;background:#fff;box-shadow:0 1px 4px rgba(0,0,0,.4),0 0 0 .5px rgba(0,0,0,.15)}
input[type=range]::-moz-range-thumb{width:20px;height:20px;border:0;border-radius:50%;background:#fff;box-shadow:0 1px 4px rgba(0,0,0,.4)}
.sw{margin-left:auto;position:relative;width:38px;height:22px;flex:none}
.sw input{opacity:0;position:absolute;inset:0;margin:0;cursor:pointer;z-index:2}
.sw i{position:absolute;inset:0;border-radius:11px;background:var(--ctl);transition:background .2s}
.sw i:after{content:"";position:absolute;top:2px;left:2px;width:18px;height:18px;border-radius:50%;background:#fff;box-shadow:0 1px 3px rgba(0,0,0,.35);transition:transform .2s}
.sw input:checked+i{background:#30d158}.sw input:checked+i:after{transform:translateX(16px)}
.kv{display:flex;justify-content:space-between;padding:8px 0;border-top:1px solid var(--sep)}
.kv:first-of-type{border-top:0}.kv b{font-weight:400;color:var(--mut);font-variant-numeric:tabular-nums}
#st{color:var(--mut);margin-top:10px;font-size:12px}
</style></head><body>
<div class="win">
 <div class="tb"><div class="dots"><i></i><i></i><i></i></div>
  <div class="tt">ESP32-S3 Cam</div><span class="live" id="lv"><b></b><span id="lt">Offline</span></span><a class="gear" href="/settings" title="Settings">&#9881;</a></div>
 <div class="main">
  <div>
   <div class="vw"><img id="v" alt="live stream"></div>
   <div class="tools">
    <button class="p" id="pl">Pause</button><button id="sn">Snapshot</button>
    <button id="dl">Save Frame</button><button id="fs">Full Screen</button>
    <select id="framesize" style="margin-left:auto">
     <option value="6">QVGA 320x240</option><option value="10">VGA 640x480</option>
     <option value="11" selected>SVGA 800x600</option><option value="12">XGA 1024x768</option>
     <option value="13">HD 1280x720</option><option value="14">SXGA 1280x1024</option>
     <option value="15">UXGA 1600x1200</option><option value="16">FHD 1920x1080</option>
     <option value="19">QXGA 2048x1536</option><option value="20">QHD 2560x1440</option>
     <option value="23">QSXGA 2560x1920</option><option value="24">5MP 2592x1944</option>
    </select>
   </div>
   <div id="st">Connecting…</div>
  </div>
  <div>
   <div class="card"><h2>Image</h2>
    <div class="r"><span>Quality</span><input type="range" id="quality" min="4" max="63" value="12"><em></em></div>
    <div class="r"><span>Brightness</span><input type="range" id="brightness" min="-2" max="2" value="0"><em></em></div>
    <div class="r"><span>Contrast</span><input type="range" id="contrast" min="-2" max="2" value="0"><em></em></div>
    <div class="r"><span>Saturation</span><input type="range" id="saturation" min="-2" max="2" value="0"><em></em></div>
    <div class="r"><span>Mirror</span><label class="sw"><input type="checkbox" id="hmirror"><i></i></label></div>
    <div class="r"><span>Flip</span><label class="sw"><input type="checkbox" id="vflip"><i></i></label></div>
   </div>
   <div class="card"><h2>System</h2>
    <div class="kv">IP<b id="k-ip">–</b></div><div class="kv">Wi-Fi<b id="k-rssi">–</b></div>
    <div class="kv">Heap<b id="k-heap">–</b></div><div class="kv">PSRAM<b id="k-psram">–</b></div>
    <div class="kv">Chip temp<b id="k-temp">–</b></div><div class="kv">Uptime<b id="k-up">–</b></div>
   </div>
  </div>
 </div>
</div>
<script>
const $=i=>document.getElementById(i),v=$('v'),st=$('st'),lv=$('lv'),lt=$('lt');
const H=location.hostname;let on=true,rt;
const S='http://'+H+':81/stream';
function live(f,t){lv.classList.toggle('on',f);lt.textContent=t}
function play(){clearTimeout(rt);v.src=S+'?t='+Date.now();st.textContent='Connecting…';live(false,'Connecting')}
v.onload=()=>{st.textContent='Streaming from '+H;live(true,'Live')};
v.onerror=()=>{st.textContent='Stream error, retrying…';live(false,'Offline');if(on)rt=setTimeout(play,3000)};
$('pl').onclick=e=>{on=!on;e.target.textContent=on?'Pause':'Resume';on?play():(v.removeAttribute('src'),st.textContent='Paused',live(false,'Paused'))};
$('sn').onclick=()=>window.open('/capture?t='+Date.now());
$('fs').onclick=()=>v.requestFullscreen&&v.requestFullscreen();
$('dl').onclick=async()=>{const b=await (await fetch('/capture?t='+Date.now())).blob();
 const a=document.createElement('a');a.href=URL.createObjectURL(b);a.download='cam-'+Date.now()+'.jpg';a.click()};
function ctl(k,val){fetch('/control?var='+k+'&val='+val).catch(()=>{})}
$('framesize').onchange=e=>{ctl('framesize',e.target.value);setTimeout(play,400)};
['quality','brightness','contrast','saturation'].forEach(k=>{const el=$(k),o=el.parentNode.querySelector('em');
 el.oninput=()=>o.textContent=el.value;el.onchange=()=>ctl(k,el.value);o.textContent=el.value});
['hmirror','vflip'].forEach(k=>$(k).onchange=e=>ctl(k,e.target.checked?1:0));
async function info(){try{const j=await (await fetch('/status')).json();
 $('k-ip').textContent=j.ip;$('k-rssi').textContent=j.rssi+' dBm';$('k-heap').textContent=Math.round(j.heap/1024)+' kB';
 $('k-psram').textContent=Math.round(j.psram/1024)+' kB';$('k-temp').textContent=j.temp.toFixed(1)+' °C';$('k-up').textContent=j.uptime+' s';
 if(document.activeElement.type!=='range'){['framesize','quality','brightness','contrast','saturation'].forEach(k=>{$(k).value=j[k];
  const o=$(k).parentNode.querySelector('em');if(o&&$(k).type==='range')o.textContent=j[k]});
  $('hmirror').checked=!!j.hmirror;$('vflip').checked=!!j.vflip}}catch(e){}}
setInterval(info,5000);info();play();
</script></body></html>)HTML";

// ---------- handlers ----------
static esp_err_t index_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t capture_handler(httpd_req_t *req) {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) { httpd_resp_send_500(req); return ESP_FAIL; }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  esp_err_t r = httpd_resp_send(req, (const char *)fb->buf, fb->len);
  esp_camera_fb_return(fb);
  return r;
}

static esp_err_t stream_handler(httpd_req_t *req) {
  esp_err_t res = httpd_resp_set_type(req, STREAM_CT);
  if (res != ESP_OK) return res;
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  char part[64];
  while (true) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) { res = ESP_FAIL; break; }
    size_t hl = snprintf(part, sizeof(part), STREAM_PART, (unsigned)fb->len);
    res = httpd_resp_send_chunk(req, STREAM_BOUNDARY, strlen(STREAM_BOUNDARY));
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, part, hl);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char *)fb->buf, fb->len);
    esp_camera_fb_return(fb);
    if (res != ESP_OK) break;   // client disconnected
  }
  return res;
}

static esp_err_t status_handler(httpd_req_t *req) {
  sensor_t *s = esp_camera_sensor_get();
  char buf[420];
  snprintf(buf, sizeof(buf),
    "{\"ip\":\"%s\",\"rssi\":%d,\"heap\":%u,\"psram\":%u,\"temp\":%.1f,\"uptime\":%lu,"
    "\"framesize\":%d,\"quality\":%d,\"brightness\":%d,\"contrast\":%d,\"saturation\":%d,"
    "\"hmirror\":%d,\"vflip\":%d}",
    WiFi.localIP().toString().c_str(), WiFi.RSSI(), (unsigned)ESP.getFreeHeap(),
    (unsigned)ESP.getFreePsram(), temperatureRead(), millis() / 1000,
    s->status.framesize, s->status.quality, s->status.brightness, s->status.contrast,
    s->status.saturation, s->status.hmirror, s->status.vflip);
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t control_handler(httpd_req_t *req) {
  char q[64], var[24], val[12];
  if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
      httpd_query_key_value(q, "var", var, sizeof(var)) != ESP_OK ||
      httpd_query_key_value(q, "val", val, sizeof(val)) != ESP_OK) {
    httpd_resp_send_404(req); return ESP_FAIL;
  }
  int v = atoi(val), r = 0;
  sensor_t *s = esp_camera_sensor_get();
  if      (!strcmp(var, "framesize"))  r = s->set_framesize(s, (framesize_t)v);
  else if (!strcmp(var, "quality"))    r = s->set_quality(s, v);
  else if (!strcmp(var, "brightness")) r = s->set_brightness(s, v);
  else if (!strcmp(var, "contrast"))   r = s->set_contrast(s, v);
  else if (!strcmp(var, "saturation")) r = s->set_saturation(s, v);
  else if (!strcmp(var, "hmirror"))    r = s->set_hmirror(s, v);
  else if (!strcmp(var, "vflip"))      r = s->set_vflip(s, v);
  else r = -1;
  if (r) { httpd_resp_send_500(req); return ESP_FAIL; }
  return httpd_resp_send(req, "OK", 2);
}

// ---------- settings / OTA / Wi-Fi ----------
static const char SETTINGS_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="color-scheme" content="light dark">
<title>Settings · ESP32-S3 Cam</title>
<style>
:root{--bg:#e9e9ee;--win:rgba(255,255,255,.72);--card:rgba(255,255,255,.65);--sep:rgba(0,0,0,.1);
--fg:#1d1d1f;--mut:#6e6e73;--ac:#007aff;--ctl:rgba(120,120,128,.16);--sh:0 20px 50px rgba(0,0,0,.18),0 0 0 .5px rgba(0,0,0,.2)}
@media(prefers-color-scheme:dark){:root{--bg:#1a1a1d;--win:rgba(44,44,48,.72);--card:rgba(60,60,66,.6);--sep:rgba(255,255,255,.12);
--fg:#f5f5f7;--mut:#98989f;--ac:#0a84ff;--ctl:rgba(120,120,128,.32);--sh:0 20px 50px rgba(0,0,0,.6),0 0 0 .5px rgba(255,255,255,.15)}}
*{box-sizing:border-box}
body{margin:0;min-height:100vh;padding:24px 16px;color:var(--fg);
font:13px/1.4 -apple-system,BlinkMacSystemFont,"SF Pro Text","Helvetica Neue",system-ui,sans-serif;
background:radial-gradient(1200px 700px at 15% -10%,#7aa7ff55,transparent),radial-gradient(900px 600px at 95% 110%,#c58bff55,transparent),var(--bg)}
.win{max-width:640px;margin:auto;border-radius:12px;background:var(--win);box-shadow:var(--sh);overflow:hidden;
-webkit-backdrop-filter:saturate(180%) blur(30px);backdrop-filter:saturate(180%) blur(30px)}
.tb{display:flex;align-items:center;gap:8px;padding:12px 14px;border-bottom:1px solid var(--sep)}
.dots{display:flex;gap:8px}.dots i{width:12px;height:12px;border-radius:50%;display:block}
.dots i:nth-child(1){background:#ff5f57}.dots i:nth-child(2){background:#febc2e}.dots i:nth-child(3){background:#28c840}
.tt{flex:1;text-align:center;font-weight:600;margin-right:52px}
a.back{color:var(--ac);text-decoration:none;font-weight:500}
.main{padding:16px}
.card{background:var(--card);border-radius:10px;padding:4px 14px;box-shadow:0 0 0 .5px var(--sep);margin-bottom:14px}
.card h2{font-size:11px;font-weight:600;text-transform:uppercase;letter-spacing:.04em;color:var(--mut);margin:12px 0 4px}
.r{display:flex;align-items:center;gap:10px;padding:9px 0;border-top:1px solid var(--sep)}
.r:first-of-type{border-top:0}.r>span{flex:0 0 96px}.r b{font-weight:400;color:var(--mut);margin-left:auto;text-align:right;word-break:break-all}
input[type=text],input[type=password],input[type=file]{flex:1;min-width:0;font:inherit;color:var(--fg);background:var(--ctl);border:0;border-radius:7px;padding:6px 10px;outline:0}
input:focus{box-shadow:0 0 0 3px color-mix(in srgb,var(--ac) 40%,transparent)}
button{font:inherit;color:var(--fg);background:var(--ctl);border:0;border-radius:7px;padding:6px 12px;cursor:pointer}
button:active{filter:brightness(.85)}button:disabled{opacity:.5}
button.p{background:var(--ac);color:#fff;font-weight:500}button.d{background:#ff453a;color:#fff}
.net{display:flex;align-items:center;gap:8px;width:100%;text-align:left;border-radius:0;background:none;border-top:1px solid var(--sep);padding:9px 0}
.net:first-child{border-top:0}.net em{font-style:normal;color:var(--mut);margin-left:auto;font-variant-numeric:tabular-nums}
.bars{display:inline-flex;gap:2px;align-items:flex-end;height:12px}.bars i{width:3px;background:var(--ctl);border-radius:1px}.bars i.on{background:var(--fg)}
.msg{color:var(--mut);padding:6px 0 10px;min-height:20px}
progress{width:100%;height:6px;accent-color:var(--ac)}
.row{display:flex;gap:8px;flex-wrap:wrap;padding:10px 0}
code{background:var(--ctl);padding:2px 5px;border-radius:4px;font-size:12px;word-break:break-all}
</style></head><body>
<div class="win">
 <div class="tb"><div class="dots"><i></i><i></i><i></i></div><div class="tt">Settings</div><a class="back" href="/">Camera</a></div>
 <div class="main">

  <div class="card"><h2>Wi-Fi</h2>
   <div class="r"><span>Status</span><b id="w-st">–</b></div>
   <div class="r"><span>Signal</span><b id="w-rssi">–</b></div>
   <div class="row"><button id="scan">Scan for networks</button></div>
   <div id="nets"></div>
   <div class="r"><span>Network</span><input type="text" id="ssid" maxlength="32" placeholder="SSID" autocapitalize="off" autocorrect="off"></div>
   <div class="r"><span>Password</span><input type="password" id="pass" maxlength="63" placeholder="leave blank to keep current" autocomplete="new-password"><button id="eye" type="button">Show</button></div>
   <div class="r"><span>Hostname</span><input type="text" id="host" maxlength="32" placeholder="esp32s3-cam" autocapitalize="off"></div>
   <div class="row"><button class="p" id="save">Save &amp; reboot</button></div>
   <div class="msg" id="wMsg"></div>
  </div>

  <div class="card"><h2>Firmware update (OTA)</h2>
   <div class="r"><span>Version</span><b id="f-ver">–</b></div>
   <div class="r"><span>Running slot</span><b id="f-slot">–</b></div>
   <div class="r"><span>Firmware size</span><b id="f-size">–</b></div>
   <div class="r"><span>Free slot</span><b id="f-free">–</b></div>
   <div class="r"><span>File</span><input type="file" id="bin" accept=".bin"></div>
   <progress id="bar" max="100" value="0" style="display:none"></progress>
   <div class="row"><button class="p" id="flash">Upload &amp; flash</button></div>
   <div class="msg" id="fMsg">Choose the <code>.bin</code> from <i>Sketch → Export Compiled Binary</i> (the file without <code>bootloader</code> / <code>partitions</code> in its name).</div>
   <div class="r"><span>From a PC</span><b id="f-cli" style="text-align:left;margin:0"></b></div>
  </div>

  <div class="card"><h2>System</h2>
   <div class="r"><span>Chip</span><b id="s-chip">–</b></div>
   <div class="r"><span>Uptime</span><b id="s-up">–</b></div>
   <div class="row"><button id="rb">Reboot</button><button class="d" id="fr">Factory reset</button></div>
   <div class="msg" id="yMsg"></div>
  </div>
 </div>
</div>
<script>
const $=i=>document.getElementById(i);let cur={};
const H=()=>({});
async function api(m,u,b){const r=await fetch(u,{method:m,headers:Object.assign(H(),b?{'Content-Type':'application/x-www-form-urlencoded'}:{}),body:b});
 const t=await r.text();if(!r.ok)throw new Error(t||r.status);return t}
const fmt=n=>n>1048576?(n/1048576).toFixed(2)+' MB':Math.round(n/1024)+' KB';
async function load(){try{const j=JSON.parse(await api('GET','/api/settings'));cur=j;
 $('w-st').textContent=j.ap?('Setup hotspot "'+j.ap_ssid+'" ('+j.ap_ip+')'+(j.sta?' + connected':'')):('Connected to '+j.ssid);
 $('w-rssi').textContent=j.sta?j.rssi+' dBm · '+j.ip:'not connected';
 if(!$('ssid').value)$('ssid').value=j.ssid;if(!$('host').value)$('host').value=j.host;
 $('f-ver').textContent=j.ver;$('f-slot').textContent=j.slot;$('f-size').textContent=fmt(j.size);$('f-free').textContent=fmt(j.free);
 $('f-cli').innerHTML='<code>curl --data-binary @sketch.ino.bin http://'+j.host+'.local/update</code>';
 $('s-chip').textContent=j.chip+' · '+j.cores+' cores · '+j.mhz+' MHz';$('s-up').textContent=Math.floor(j.up/60)+' min'}catch(e){}}
function bars(r){const n=r>-55?4:r>-65?3:r>-75?2:1;let s='<span class="bars">';for(let i=1;i<=4;i++)s+='<i class="'+(i<=n?'on':'')+'" style="height:'+(3+i*2.5)+'px"></i>';return s+'</span>'}
$('scan').onclick=async()=>{const b=$('scan'),n=$('nets');b.disabled=true;b.textContent='Scanning…';
 try{const l=JSON.parse(await (await fetch('/api/scan')).text());l.sort((a,b)=>b.rssi-a.rssi);n.innerHTML='';
  if(!l.length)n.innerHTML='<div class="msg">No networks found</div>';
  l.forEach(x=>{const e=document.createElement('button');e.type='button';e.className='net';
   e.innerHTML=bars(x.rssi)+'<span></span><em>'+(x.enc?'🔒 ':'')+x.rssi+' dBm</em>';e.children[1].textContent=x.ssid||'(hidden)';
   e.onclick=()=>{$('ssid').value=x.ssid;$('pass').focus()};n.appendChild(e)})}
 catch(e){n.innerHTML='<div class="msg">Scan failed</div>'}b.disabled=false;b.textContent='Scan for networks'};
$('eye').onclick=()=>{const p=$('pass');p.type=p.type==='password'?'text':'password';$('eye').textContent=p.type==='password'?'Show':'Hide'};
const q=o=>Object.keys(o).map(k=>encodeURIComponent(k)+'='+encodeURIComponent(o[k])).join('&');
$('save').onclick=async()=>{const m=$('wMsg'),o={ssid:$('ssid').value.trim(),host:$('host').value.trim()};
 if(!o.ssid){m.textContent='Enter a network name';return}
 if($('pass').value||o.ssid!==cur.ssid)o.pass=$('pass').value;
 if(o.pass&&o.pass.length<8){m.textContent='Password must be 8–63 characters';return}
 if(!confirm('Save and reboot? If the network is unreachable the setup hotspot will start.'))return;
 try{m.textContent='Saving…';await api('POST','/api/save',q(o));m.textContent='Saved. Rebooting… reconnect to the new network and open http://'+(o.host||cur.host)+'.local/'}
 catch(e){m.textContent='Failed: '+e.message}};
$('flash').onclick=()=>{const f=$('bin').files[0],m=$('fMsg'),p=$('bar'),b=$('flash');
 if(!f){m.textContent='Choose a .bin file first';return}
 if(!confirm('Flash '+f.name+' ('+fmt(f.size)+')? The camera will reboot.'))return;
 const x=new XMLHttpRequest();x.open('POST','/update');
 x.upload.onprogress=e=>{if(e.lengthComputable){p.style.display='block';p.value=e.loaded*100/e.total;m.textContent='Uploading '+Math.round(p.value)+'%'}};
 x.onload=()=>{if(x.status==200){p.value=100;m.textContent='Done – rebooting, back to the camera in 15 s';setTimeout(()=>location.href='/',15000)}
  else{b.disabled=false;m.textContent='Failed: '+x.responseText}};
 x.onerror=()=>{b.disabled=false;m.textContent='Connection lost'};
 b.disabled=true;m.textContent='Uploading…';x.send(f)};
$('rb').onclick=async()=>{if(!confirm('Reboot the camera?'))return;try{await api('POST','/api/reboot');$('yMsg').textContent='Rebooting…'}catch(e){$('yMsg').textContent=e.message}};
$('fr').onclick=async()=>{if(!confirm('Erase saved Wi-Fi and settings and reboot?'))return;try{await api('POST','/api/factory');$('yMsg').textContent='Reset. Rebooting…'}catch(e){$('yMsg').textContent=e.message}};
load();setInterval(load,10000);
</script></body></html>)HTML";

static String urlDecode(const char *p) {
  String o; o.reserve(strlen(p));
  for (; *p; p++) {
    if (*p == '+') o += ' ';
    else if (*p == '%' && isxdigit(p[1]) && isxdigit(p[2])) { char h[3] = {p[1], p[2], 0}; o += (char)strtol(h, NULL, 16); p += 2; }
    else o += *p;
  }
  return o;
}
static String jsonEsc(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c < 0x20) o += ' ';
    else o += c;
  }
  return o;
}
static bool authed(httpd_req_t *) { return true; }   // no password by design (LAN only)
static esp_err_t deny(httpd_req_t *req) {
  httpd_resp_set_status(req, "401 Unauthorized");
  httpd_resp_send(req, "unauthorized (access key required)", HTTPD_RESP_USE_STRLEN);
  return ESP_FAIL;
}
static bool readBody(httpd_req_t *req, char *buf, size_t cap) {
  if (req->content_len == 0 || req->content_len >= cap) return false;
  size_t got = 0;
  while (got < req->content_len) {
    int r = httpd_req_recv(req, buf + got, req->content_len - got);
    if (r <= 0) return false;
    got += r;
  }
  buf[got] = 0;
  return true;
}
static bool formGet(const char *body, const char *key, String &out) {
  char raw[260];
  if (httpd_query_key_value(body, key, raw, sizeof(raw)) != ESP_OK) return false;
  out = urlDecode(raw);
  return true;
}
static bool validHost(const String &h) {
  if (h.length() < 1 || h.length() > 32) return false;
  for (size_t i = 0; i < h.length(); i++) { char c = h[i]; if (!(isalnum(c) || c == '-')) return false; }
  return true;
}

static esp_err_t settings_page_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, SETTINGS_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_settings_handler(httpd_req_t *req) {
  const esp_partition_t *run = esp_ota_get_running_partition();
  bool sta = WiFi.status() == WL_CONNECTED;
  String j = "{\"ver\":\"" FW_VERSION "\",\"ssid\":\"" + jsonEsc(g_ssid) + "\",\"host\":\"" + jsonEsc(g_host) +
    "\",\"ap\":" + (g_apMode ? "true" : "false") + ",\"ap_ssid\":\"" + jsonEsc(WiFi.softAPSSID()) +
    "\",\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\",\"sta\":" + (sta ? "true" : "false") +
    ",\"ip\":\"" + WiFi.localIP().toString() + "\",\"rssi\":" + String(sta ? WiFi.RSSI() : 0) +
    ",\"slot\":\"" + (run ? run->label : "?") + "\",\"size\":" + String((unsigned)ESP.getSketchSize()) +
    ",\"free\":" + String((unsigned)ESP.getFreeSketchSpace()) + ",\"chip\":\"" + ESP.getChipModel() +
    "\",\"cores\":" + String(ESP.getChipCores()) + ",\"mhz\":" + String(ESP.getCpuFreqMHz()) +
    ",\"up\":" + String((unsigned long)(millis() / 1000)) + "}";
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, j.c_str(), HTTPD_RESP_USE_STRLEN);
}

// Scan is open (no secrets in the reply), like the reference project.
static esp_err_t api_scan_handler(httpd_req_t *req) {
  int n = WiFi.scanNetworks();
  String j = "[";
  for (int i = 0; i < n && i < 25; i++) {
    if (i) j += ',';
    j += "{\"ssid\":\"" + jsonEsc(WiFi.SSID(i)) + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
         ",\"enc\":" + (WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  j += "]";
  WiFi.scanDelete();
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, j.c_str(), HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_save_handler(httpd_req_t *req) {
  if (!authed(req)) return deny(req);
  char body[700];
  if (!readBody(req, body, sizeof(body))) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body"); return ESP_FAIL; }
  String ssid, pass, host, kp;
  bool hasSsid = formGet(body, "ssid", ssid), hasPass = formGet(body, "pass", pass);
  bool hasHost = formGet(body, "host", host), hasKey = false;
  if ((hasSsid && (ssid.length() < 1 || ssid.length() > 32)) ||
      (hasPass && pass.length() && (pass.length() < 8 || pass.length() > 63)) ||
      (hasHost && host.length() && !validHost(host)) ||
      false) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid value"); return ESP_FAIL;
  }
  prefs.begin("cam", false);
  if (hasSsid) { prefs.putString("ssid", ssid); g_ssid = ssid; }
  if (hasPass) { prefs.putString("pass", pass); g_pass = pass; }
  if (hasHost && host.length()) { host.toLowerCase(); prefs.putString("host", host); g_host = host; }
  prefs.end();
  httpd_resp_send(req, "OK", 2);
  if (hasSsid || hasPass || hasHost) g_rebootAt = millis() + 1200;   // Wi-Fi/host changes need a reboot
  return ESP_OK;
}

static esp_err_t api_reboot_handler(httpd_req_t *req) {
  if (!authed(req)) return deny(req);
  httpd_resp_send(req, "OK", 2);
  g_rebootAt = millis() + 800;
  return ESP_OK;
}
static esp_err_t api_factory_handler(httpd_req_t *req) {
  if (!authed(req)) return deny(req);
  prefs.begin("cam", false); prefs.clear(); prefs.end();
  httpd_resp_send(req, "OK", 2);
  g_rebootAt = millis() + 800;
  return ESP_OK;
}

// Raw-binary firmware upload: POST /update, body = the .bin.
static esp_err_t update_handler(httpd_req_t *req) {
  if (!authed(req)) return deny(req);
  size_t total = req->content_len;
  if (total < 100000) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "file too small to be a firmware"); return ESP_FAIL; }
  uint8_t *buf = (uint8_t *)malloc(2048);
  if (!buf) { httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory"); return ESP_FAIL; }
  String err;
  size_t got = 0;
  while (got < total && !err.length()) {
    int r = httpd_req_recv(req, (char *)buf, min((size_t)2048, total - got));
    if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (r <= 0) { err = "upload interrupted"; break; }
    if (got == 0) {
      if (buf[0] != 0xE9) { err = "not an ESP32 firmware image (bad magic byte)"; break; }
      Serial.printf("OTA(web) start, %u bytes\n", (unsigned)total);
      if (!Update.begin(total, U_FLASH)) { err = Update.errorString(); break; }
    }
    if (Update.write(buf, r) != (size_t)r) { err = Update.errorString(); break; }
    got += r;
  }
  free(buf);
  if (!err.length() && !Update.end(true)) err = Update.errorString();
  if (err.length()) {
    if (Update.isRunning()) Update.abort();
    Serial.printf("OTA(web) FAIL: %s\n", err.c_str());
    httpd_resp_set_status(req, "500 Internal Server Error");
    httpd_resp_send(req, err.c_str(), HTTPD_RESP_USE_STRLEN);
    return ESP_FAIL;
  }
  Serial.println("OTA(web) ok, rebooting");
  httpd_resp_send(req, "OK, rebooting", HTTPD_RESP_USE_STRLEN);
  g_rebootAt = millis() + 800;
  return ESP_OK;
}

// Captive portal: while the setup hotspot is up, unknown URLs go to /settings.
static esp_err_t not_found_handler(httpd_req_t *req, httpd_err_code_t) {
  if (g_apMode) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", ("http://" + WiFi.softAPIP().toString() + "/settings").c_str());
    return httpd_resp_send(req, NULL, 0);
  }
  httpd_resp_send_404(req);
  return ESP_OK;
}

static void startServers() {
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.max_uri_handlers = 16;
  cfg.stack_size = 8192;
  cfg.lru_purge_enable = true;
  httpd_uri_t uris[] = {
    {"/", HTTP_GET, index_handler, NULL},
    {"/capture", HTTP_GET, capture_handler, NULL},
    {"/status", HTTP_GET, status_handler, NULL},
    {"/control", HTTP_GET, control_handler, NULL},
    {"/settings", HTTP_GET, settings_page_handler, NULL},
    {"/api/settings", HTTP_GET, api_settings_handler, NULL},
    {"/api/scan", HTTP_GET, api_scan_handler, NULL},
    {"/api/save", HTTP_POST, api_save_handler, NULL},
    {"/api/reboot", HTTP_POST, api_reboot_handler, NULL},
    {"/api/factory", HTTP_POST, api_factory_handler, NULL},
    {"/update", HTTP_POST, update_handler, NULL},
  };
  if (httpd_start(&ui_httpd, &cfg) == ESP_OK) {
    for (auto &u : uris) httpd_register_uri_handler(ui_httpd, &u);
    httpd_register_err_handler(ui_httpd, HTTPD_404_NOT_FOUND, not_found_handler);
  }
  cfg.server_port += 1;       // 81
  cfg.ctrl_port += 1;
  httpd_uri_t str = {"/stream", HTTP_GET, stream_handler, NULL};
  if (httpd_start(&stream_httpd, &cfg) == ESP_OK)
    httpd_register_uri_handler(stream_httpd, &str);
}

// ---------- Wi-Fi: station + setup hotspot fallback ----------
static void loadSettings() {
  prefs.begin("cam", false);
  if (!prefs.isKey("ssid")) {                 // first boot: seed from secrets.h
    prefs.putString("ssid", WIFI_SSID);
    prefs.putString("pass", WIFI_PASS);
    prefs.putString("host", "esp32s3-cam");
  }
  g_ssid = prefs.getString("ssid", WIFI_SSID);
  g_pass = prefs.getString("pass", WIFI_PASS);
  g_host = prefs.getString("host", "esp32s3-cam");
  prefs.end();
}

static void startSetupAp() {
  if (g_apMode) return;
  String apName = "esp32s3-cam-setup";
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(apName.c_str());                  // open hotspot, setup only
  g_dns.setErrorReplyCode(DNSReplyCode::NoError);
  g_dns.start(53, "*", WiFi.softAPIP());
  g_apMode = true;
  Serial.printf("Setup hotspot \"%s\" (open) -> http://%s/settings\n",
                apName.c_str(), WiFi.softAPIP().toString().c_str());
}
static void stopSetupAp() {
  g_dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  g_apMode = false;
  Serial.println("Setup hotspot stopped");
}

static void startNetServices() {
  if (g_netUp) return;
  g_netUp = true;
  ArduinoOTA.setHostname(g_host.c_str());       // no password: simple LAN OTA
  ArduinoOTA.onStart([]() { Serial.println("OTA start"); });
  ArduinoOTA.onEnd([]() { Serial.println("\nOTA done, rebooting"); });
  ArduinoOTA.onProgress([](unsigned p, unsigned t) { Serial.printf("OTA %u%%\r", p * 100 / t); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("OTA error %u\n", e); });
  ArduinoOTA.begin();                           // starts mDNS <host>.local + _arduino._tcp
  MDNS.addService("http", "tcp", 80);
  Serial.printf("mDNS: http://%s.local/  (OTA: %s.local)\n", g_host.c_str(), g_host.c_str());
}

static bool initCamera() {
  camera_config_t c = {};
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM; c.pin_d1 = Y3_GPIO_NUM; c.pin_d2 = Y4_GPIO_NUM; c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM; c.pin_d5 = Y7_GPIO_NUM; c.pin_d6 = Y8_GPIO_NUM; c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk = XCLK_GPIO_NUM; c.pin_pclk = PCLK_GPIO_NUM;
  c.pin_vsync = VSYNC_GPIO_NUM; c.pin_href = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM; c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn = PWDN_GPIO_NUM; c.pin_reset = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = FRAMESIZE_SVGA;     // 800x600 (raise to XGA once stable)
  c.jpeg_quality = 12;
  c.fb_count = 2;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;
  esp_err_t e = esp_camera_init(&c);
  if (e != ESP_OK) { Serial.printf("Camera init failed 0x%x\n", e); return false; }
  sensor_t *s = esp_camera_sensor_get();
  Serial.printf("Camera init OK, sensor PID 0x%04x%s\n", s->id.PID, s->id.PID == OV5640_PID ? " (OV5640)" : "");
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("ESP32-S3 Cam v" FW_VERSION);
  if (!psramFound()) Serial.println("WARNING: PSRAM not found - set Tools > PSRAM > OPI PSRAM");
  loadSettings();
  if (!initCamera()) { delay(5000); ESP.restart(); }

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);              // power_save_mode: NONE
  WiFi.setHostname(g_host.c_str());
  WiFi.begin(g_ssid.c_str(), g_pass.c_str());
  Serial.printf("WiFi \"%s\"", g_ssid.c_str());
  uint32_t t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 20000) { delay(300); Serial.print('.'); }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nIP: http://%s/\n", WiFi.localIP().toString().c_str());
    startNetServices();
  } else {
    Serial.println("\nWiFi failed -> starting setup hotspot");
    startSetupAp();
  }
  startServers();
}

void loop() {
  static uint32_t lastTry = 0, idleSince = 0;
  ArduinoOTA.handle();
  if (g_apMode) g_dns.processNextRequest();
  if (g_rebootAt && (int32_t)(millis() - g_rebootAt) >= 0) { Serial.flush(); ESP.restart(); }

  bool up = WiFi.status() == WL_CONNECTED;
  if (up && !g_netUp) startNetServices();
  if (!up && !g_apMode && millis() - lastTry > 30000) {       // lost Wi-Fi: retry, then open hotspot
    lastTry = millis();
    WiFi.disconnect(); WiFi.begin(g_ssid.c_str(), g_pass.c_str());
    if (millis() > 60000 && !g_netUp) startSetupAp();
  }
  if (g_apMode) {
    if (!up && WiFi.softAPgetStationNum() == 0 && millis() - lastTry > 15000) {   // retry saved network only while nobody is joined
      lastTry = millis(); WiFi.begin(g_ssid.c_str(), g_pass.c_str());
    }
    if (up && WiFi.softAPgetStationNum() == 0) {              // back online, hotspot idle -> close it
      if (!idleSince) idleSince = millis();
      if (millis() - idleSince > 15000) { stopSetupAp(); idleSince = 0; }
    } else idleSince = 0;
  }
  delay(20);
}
