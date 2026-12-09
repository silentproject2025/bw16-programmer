#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>
#include <mutex>
#include <vector>
#include <algorithm>
#include "pins.h"
#include "bw16.h"
#include "bootdata.h"

static const char* AP_SSID = "BW16-Programmer";
static const char* AP_PASS = "bw16flash";   // min 8 karakter, ganti sesuka lo

WebServer server(80);
BW16 bw(Serial1, PIN_BW_RX, PIN_BW_TX, PIN_BW_RST, PIN_BW_DL);

/* ---------- log & status (dibaca web UI lewat polling) ---------- */
static std::mutex mx;
static String logbuf;
static volatile int pct = 0;
static volatile bool busy = false;
static String stText = "Siap.";

static void L(const String& s) {
  std::lock_guard<std::mutex> g(mx);
  logbuf += s + "\n";
  if (logbuf.length() > 6000) logbuf.remove(0, logbuf.length() - 4000);
  Serial.println(s);
}

/* ---------- file firmware di LittleFS: /fw/<addr hex>__<nama> ---------- */
struct Item { uint32_t addr; String name; Src src; };

static std::vector<Item> listFiles() {
  std::vector<Item> v;
  File d = LittleFS.open("/fw");
  if (!d) return v;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String n = f.name();                         // "<addr>__<nama>"
    int k = n.indexOf("__");
    if (k < 1) continue;
    Item it;
    it.addr = strtoul(n.substring(0, k).c_str(), nullptr, 16);
    it.name = n.substring(k + 2);
    it.src.path = "/fw/" + n;
    it.src.len = f.size();
    v.push_back(it);
  }
  std::sort(v.begin(), v.end(), [](const Item& a, const Item& b) { return a.addr < b.addr; });
  return v;
}

/* ---------- task flash ---------- */
static bool withBoot = true, withVerify = true;
static uint32_t flashBaud = 921600;

static void flashTask(void*) {
  std::vector<Item> items;
  if (withBoot) {
    Item a; a.addr = 0;      a.name = "km0_boot_all.bin"; a.src.mem = BOOT_KM0; a.src.len = BOOT_KM0_LEN; items.push_back(a);
    Item b; b.addr = 0x4000; b.name = "km4_boot_all.bin"; b.src.mem = BOOT_KM4; b.src.len = BOOT_KM4_LEN; items.push_back(b);
  }
  for (auto& it : listFiles()) items.push_back(it);

  Src loader; loader.mem = BOOT_LOADER; loader.len = BOOT_LOADER_LEN;
  bool ok = false;
  do {
    if (items.empty()) { L("Tidak ada file untuk di-flash."); break; }
    size_t total = 0;
    for (auto& it : items) total += ((it.src.len + 4095) / 4096) * 4096 + it.src.len * (withVerify ? 2 : 1);
    size_t done = 0;
    auto prog = [&](size_t n) { done += n; pct = (int)min<size_t>(100, done * 100 / total); };

    stText = "Menghubungi ROM...";
    bw.err = "";
    bw.setBaud115200();
    bw.enterDownload();
    if (!bw.floader(flashBaud, loader)) { L("Error: " + bw.err); break; }

    bool good = true;
    for (auto& it : items) {
      if (!it.src.open()) { L("Gagal buka " + it.name); good = false; break; }
      stText = "Menghapus " + it.name;
      if (!bw.erase(it.addr, it.src.len, prog)) { L("Error: " + bw.err); good = false; it.src.close(); break; }
      stText = "Menulis " + it.name;
      L("Tulis " + it.name + " ke 0x" + String(it.addr, HEX) + " (" + String((unsigned)it.src.len) + " byte)");
      if (!bw.write(it.addr, it.src, prog)) { L("Error: " + bw.err); good = false; it.src.close(); break; }
      if (withVerify) {
        stText = "Verifikasi " + it.name;
        if (!bw.verify(it.addr, it.src, prog)) { L("Error: " + bw.err); good = false; it.src.close(); break; }
        L("Verifikasi cocok.");
      }
      it.src.close();
    }
    ok = good;
  } while (false);

  bw.setBaud115200();
  bw.resetBoard();
  L(ok ? "Selesai. Board di-reset, boot normal." : "Gagal. Board di-reset.");
  stText = ok ? "Selesai." : "Gagal.";
  if (ok) pct = 100;
  busy = false;
  vTaskDelete(nullptr);
}

/* ---------- web UI ---------- */
static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="id"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>BW16 Programmer</title>
<style>body{font:15px system-ui;margin:12px;max-width:640px}button,input,select{font:inherit;padding:8px;margin:3px 0}
#log{background:#111;color:#cfc;padding:8px;height:220px;overflow:auto;white-space:pre-wrap;font:12px monospace}
.bar{height:10px;background:#ddd}.bar div{height:100%;background:#2a7;width:0}li{margin:4px 0}</style>
<h2>BW16 Programmer</h2>
<div><b>File firmware</b><ul id="fl"></ul>
<input type="file" id="f"> alamat <input id="a" value="0x6000" size="8"> <button onclick="up()">Upload</button></div>
<div><label><input type="checkbox" id="bt" checked> Sertakan bootloader (km0 + km4 bawaan)</label><br>
<label><input type="checkbox" id="vf" checked> Verifikasi setelah tulis</label><br>
Baud <select id="bd"><option>115200</option><option>460800</option><option selected>921600</option><option>1500000</option></select></div>
<button id="go" onclick="go()">Flash BW16</button> <span id="st"></span>
<div class="bar"><div id="pb"></div></div><div id="log"></div>
<script>
const $=s=>document.getElementById(s);let from=0;
async function fl(){const r=await (await fetch('/files')).json();$('fl').innerHTML=r.map(x=>`<li>${x.name} @ 0x${x.addr.toString(16)} (${x.size} B) <button onclick="del('${x.key}')">Hapus</button></li>`).join('')||'<li>(kosong)</li>'}
async function up(){const f=$('f').files[0];if(!f)return;const fd=new FormData();fd.append('f',f,f.name);
 const r=await fetch('/upload?addr='+encodeURIComponent($('a').value),{method:'POST',body:fd});alert(await r.text());fl()}
async function del(k){await fetch('/del?k='+encodeURIComponent(k),{method:'POST'});fl()}
async function go(){await fetch(`/flash?boot=${+$('bt').checked}&verify=${+$('vf').checked}&baud=${$('bd').value}`,{method:'POST'})}
async function poll(){try{const s=await (await fetch('/status?from='+from)).json();from=s.next;
 if(s.log){const l=$('log');l.textContent+=s.log;l.scrollTop=l.scrollHeight}
 $('st').textContent=s.text;$('pb').style.width=s.pct+'%';$('go').disabled=s.busy}catch(e){}setTimeout(poll,500)}
fl();poll();
</script></html>)HTML";


static File upFile;
static String upKey, upMsg;

static void handleUpload() {
  HTTPUpload& u = server.upload();
  if (u.status == UPLOAD_FILE_START) {
    String n;
    for (char c : u.filename) n += (isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_') ? c : '_';
    uint32_t addr = strtoul(server.arg("addr").c_str(), nullptr, 0);
    char pre[12]; snprintf(pre, sizeof pre, "%06x", (unsigned)(addr & 0xffffff));
    upKey = String(pre) + "__" + n;
    LittleFS.mkdir("/fw");
    upFile = LittleFS.open("/fw/" + upKey, "w");
    upMsg = upFile ? "OK: " + upKey : "Gagal buka file (LittleFS penuh?)";
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (upFile && upFile.write(u.buf, u.currentSize) != u.currentSize) upMsg = "Gagal nulis (LittleFS penuh?)";
  } else if (u.status == UPLOAD_FILE_END) {
    if (upFile) upFile.close();
  }
}

void setup() {
  Serial.begin(115200);
  if (!LittleFS.begin(true)) Serial.println("LittleFS gagal mount");
  LittleFS.mkdir("/fw");
  bw.begin(L);

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  Serial.println("AP: " + String(AP_SSID) + "  buka http://" + WiFi.softAPIP().toString());

  server.on("/", HTTP_GET, [] { server.send_P(200, "text/html", PAGE); });
  server.on("/files", HTTP_GET, [] {
    String j = "[";
    bool first = true;
    for (auto& it : listFiles()) {
      char pre[12]; snprintf(pre, sizeof pre, "%06x", (unsigned)it.addr);
      if (!first) j += ","; first = false;
      j += "{\"name\":\"" + it.name + "\",\"addr\":" + String((unsigned long)it.addr) + ",\"size\":" + String((unsigned)it.src.len) + ",\"key\":\"" + String(pre) + "__" + it.name + "\"}";
    }
    server.send(200, "application/json", j + "]");
  });
  server.on("/upload", HTTP_POST, [] { server.send(200, "text/plain", upMsg); }, handleUpload);
  server.on("/del", HTTP_POST, [] {
    String k = server.arg("k");
    if (k.indexOf('/') < 0) LittleFS.remove("/fw/" + k);
    server.send(200, "text/plain", "ok");
  });
  server.on("/flash", HTTP_POST, [] {
    if (busy) { server.send(409, "text/plain", "sibuk"); return; }
    withBoot = server.arg("boot") != "0";
    withVerify = server.arg("verify") != "0";
    flashBaud = server.arg("baud").toInt(); if (flashBaud < 115200) flashBaud = 921600;
    busy = true; pct = 0;
    { std::lock_guard<std::mutex> g(mx); logbuf = ""; }
    xTaskCreatePinnedToCore(flashTask, "flash", 12288, nullptr, 1, nullptr, 1);
    server.send(200, "text/plain", "mulai");
  });
  server.on("/status", HTTP_GET, [] {
    String out;
    { std::lock_guard<std::mutex> g(mx); out = logbuf; logbuf = ""; }   // kirim lalu kosongkan
    out.replace("\\", "\\\\"); out.replace("\"", "\\\""); out.replace("\n", "\\n");
    String j = "{\"log\":\"" + out + "\",\"next\":0,\"text\":\"" + stText + "\",\"pct\":" + String((int)pct) + ",\"busy\":" + (busy ? "true" : "false") + "}";
    server.send(200, "application/json", j);
  });
  server.begin();
}

void loop() { server.handleClient(); delay(2); }
