#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <SPI.h>
#include <SD.h>
#include <IRremoteESP8266.h>
#include <IRrecv.h>
#include <IRsend.h>
#include <IRutils.h>
#include <ArduinoJson.h>

// ESP32-WROOM-32 DevKit pinout confirmed by user
static const uint16_t IR_TX_PIN = 25;
static const uint16_t IR_RX_PIN = 27;
static const int SD_CS_PIN = 5;
static const int SD_SCK_PIN = 18;
static const int SD_MISO_PIN = 19;
static const int SD_MOSI_PIN = 23;

static const char *AP_SSID = "IR-REMOTE";
static const char *AP_PASS = "12345678";
static const char *ROOT_DIR = "/IR_REMOTE";
static const char *DEV_DIR = "/IR_REMOTE/devices";
static const char *UPLOAD_DIR = "/IR_REMOTE/uploads";

WebServer server(80);
IRrecv irrecv(IR_RX_PIN, 1024, 50, true);
IRsend irsend(IR_TX_PIN);
decode_results results;

bool sdReady = false;
bool learning = false;
bool captured = false;
uint32_t learnStarted = 0;
String lastCaptureJson;
String lastCaptureInfo = "No signal captured yet";

// Текущий файл, который загружается с телефона на SD.
String uploadedPath;
String uploadedName;

const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html><html lang="ru"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>IR Remote</title>
<style>
:root{color-scheme:dark;--bg:#0b1020;--panel:#151d32;--line:#273451;--txt:#edf2ff;--muted:#9ba9c7;--accent:#69a7ff;--good:#43d6a0;--bad:#ff7777}*{box-sizing:border-box}body{margin:0;background:linear-gradient(145deg,#0b1020,#111a2d);color:var(--txt);font:15px system-ui,Arial}header{padding:22px 18px 12px;max-width:900px;margin:auto}h1{font-size:25px;margin:0}header p{color:var(--muted);margin:6px 0}.wrap{max-width:900px;margin:auto;padding:12px 16px 40px}.tabs{display:flex;gap:8px;flex-wrap:wrap;margin:8px 0 16px}.tab,button{border:1px solid var(--line);background:#1b2741;color:var(--txt);padding:11px 14px;border-radius:12px;font-weight:600}.tab.active,button.primary{background:#285b9e;border-color:#3979c5}.panel{background:rgba(21,29,50,.95);border:1px solid var(--line);border-radius:17px;padding:16px;margin:12px 0}.muted{color:var(--muted)}input,select{width:100%;padding:12px;border:1px solid var(--line);border-radius:10px;background:#0d1528;color:var(--txt);margin:6px 0 12px}button{cursor:pointer;margin:4px 4px 4px 0}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(125px,1fr));gap:9px}.cmd{min-height:60px}.row{display:flex;gap:8px;align-items:center;flex-wrap:wrap}.row>*{flex:1}.hidden{display:none}.status{padding:10px;border-radius:10px;background:#0d1528;color:var(--muted);margin:10px 0}.ok{color:var(--good)}.err{color:var(--bad)}small{color:var(--muted)}label{display:block;color:var(--muted);font-size:13px}
</style></head><body><header><h1>⌁ IR Remote</h1><p>Универсальный ИК-пульт · ESP32 · SD</p></header><main class="wrap"><div class="tabs"><button class="tab active" data-tab="remotes">Пульты</button><button class="tab" data-tab="learn">Обучение</button><button class="tab" data-tab="files">Файлы SD</button></div><div id="status" class="status">Подключение...</div>
<section id="remotes"><div class="panel"><div class="row"><div><label>Устройство</label><select id="device"></select></div><button class="primary" onclick="newDevice()">＋ Устройство</button></div><div id="commands" class="grid"></div></div><div class="panel"><h3>Добавить кнопку</h3><label>Название кнопки</label><input id="cmdName" placeholder="Например, Power"><button class="primary" onclick="saveLearned()">Сохранить последний сигнал в устройство</button></div></section>
<section id="learn" class="hidden"><div class="panel"><h2>Обучение ИК-сигнала</h2><p class="muted">Нажми «Начать обучение», затем направь оригинальный пульт на ИК-приёмник и нажми нужную кнопку.</p><button class="primary" onclick="startLearn()">Начать обучение</button><button onclick="refreshLearn()">Проверить сигнал</button><div id="learnInfo" class="status">Ожидание</div><label>Название команды</label><input id="learnName" placeholder="Power / Volume Up / Mode"><button class="primary" onclick="saveLearned()">Сохранить сигнал</button></div></section>
<section id="files" class="hidden"><div class="panel"><h2>Библиотека SD</h2><button onclick="loadFiles()">Обновить список</button><div id="fileList" class="status">Загрузка...</div></div><div class="panel"><h3>Импорт JSON с телефона</h3><input type="file" id="fileInput" accept=".json,application/json"><button class="primary" onclick="uploadFile()">Загрузить на SD</button><p class="muted">Формат файла: объект с полями name и rawData (массив длительностей в микросекундах).</p></div></section>
</main><script>
let devices=[];let lastCaptured=false;const $=id=>document.getElementById(id);function msg(t,err=false){$('status').textContent=t;$('status').className='status '+(err?'err':'ok')}
document.querySelectorAll('.tab').forEach(b=>b.onclick=()=>{document.querySelectorAll('.tab').forEach(x=>x.classList.toggle('active',x===b));['remotes','learn','files'].forEach(x=>$(x).classList.toggle('hidden',x!==b.dataset.tab));if(b.dataset.tab==='files')loadFiles();});
async function api(path,opt){let r=await fetch(path,opt);let j=await r.json();if(!r.ok||j.ok===false)throw Error(j.error||r.statusText);return j}
async function loadDevices(){try{let j=await api('/api/devices');devices=j.devices||[];$('device').innerHTML=devices.map(d=>`<option value="${esc(d.id)}">${esc(d.name)}</option>`).join('');if(!devices.length)$('commands').innerHTML='<p class="muted">Пока нет устройств. Создай первое.</p>';else loadCommands();msg('ESP32 готова · SD: '+(j.sd?'OK':'не найдена'),!j.sd)}catch(e){msg(e.message,true)}}
async function loadCommands(){let id=$('device').value;if(!id)return;let j=await api('/api/device?id='+encodeURIComponent(id));$('commands').innerHTML=(j.buttons||[]).map(b=>`<button class="cmd" onclick="sendCmd('${esc(id)}','${esc(b.id)}')">${esc(b.name)}</button>`).join('')||'<p class="muted">Нет кнопок. Обучи сигнал и сохрани.</p>'}
$('device').onchange=loadCommands;async function sendCmd(d,b){try{await api('/api/send',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({device:d,button:b})});msg('Команда отправлена')}catch(e){msg(e.message,true)}}
async function newDevice(){let n=prompt('Название устройства');if(!n)return;try{await api('/api/device/create',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({name:n})});await loadDevices()}catch(e){msg(e.message,true)}}
async function startLearn(){try{await api('/api/learn/start',{method:'POST'});$('learnInfo').textContent='Слушаю ИК-приёмник… нажми кнопку на оригинальном пульте';let start=Date.now();let timer=setInterval(async()=>{try{let j=await api('/api/learn/status');if(j.captured){lastCaptured=true;$('learnInfo').textContent='Сигнал получен: '+j.info;clearInterval(timer)}else if(Date.now()-start>20000){$('learnInfo').textContent='Время ожидания истекло';clearInterval(timer)}}catch(e){clearInterval(timer);$('learnInfo').textContent=e.message}},700)}catch(e){msg(e.message,true)}}
async function refreshLearn(){try{let j=await api('/api/learn/status');$('learnInfo').textContent=j.captured?'Сигнал получен: '+j.info:'Сигнал пока не получен'}catch(e){msg(e.message,true)}}
async function saveLearned(){let name=$('learnName').value||$('cmdName').value;if(!name){alert('Введи название команды');return}let device=$('device').value;if(!device){alert('Сначала создай устройство');return}try{await api('/api/learn/save',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({device,name})});$('learnInfo').textContent='Сохранено';$('cmdName').value='';$('learnName').value='';await loadCommands();msg('Сигнал сохранён на SD')}catch(e){msg(e.message,true)}}
async function loadFiles(){try{let j=await api('/api/files');$('fileList').innerHTML=j.files.map(f=>`<div>📄 ${esc(f)}</div>`).join('')||'Файлов пока нет'}catch(e){$('fileList').textContent=e.message}}
async function uploadFile(){let f=$('fileInput').files[0];if(!f){alert('Выбери JSON-файл');return}let device=$('device').value;if(!device){alert('Сначала создай и выбери устройство-пульт');return}let fd=new FormData();fd.append('file',f);fd.append('device',device);try{let r=await fetch('/api/upload?device='+encodeURIComponent(device),{method:'POST',body:fd});let j=await r.json();if(!r.ok||!j.ok)throw Error(j.error||'Ошибка загрузки');msg('Кнопка «'+j.button+'» добавлена в '+device+' на SD');$('fileInput').value='';await loadCommands();loadFiles()}catch(e){msg(e.message,true)}}
function esc(s){return String(s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]))}loadDevices();
</script></body></html>
)HTML";

String safeId(String s) {
  s.toLowerCase();
  String out;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-') out += c;
  }
  if (!out.length()) out = "device";
  return out.substring(0, 32);
}
String devicePath(const String &id) { return String(DEV_DIR) + "/" + safeId(id) + ".json"; }
bool readJsonFile(const String &path, DynamicJsonDocument &doc) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  DeserializationError e = deserializeJson(doc, f);
  f.close();
  return !e;
}
bool writeJsonFile(const String &path, JsonDocument &doc) {
  // Удаляем старый файл: FILE_WRITE сам по себе не гарантирует усечение.
  if (SD.exists(path) && !SD.remove(path)) return false;
  File f = SD.open(path, FILE_WRITE);
  if (!f) return false;
  size_t n = serializeJson(doc, f);
  f.flush();
  f.close();
  return n > 0;
}
void sendError(int code, const String &msg) {
  DynamicJsonDocument d(256); d["ok"] = false; d["error"] = msg;
  String out; serializeJson(d, out); server.send(code, "application/json", out);
}
void sendDoc(JsonDocument &d) { String out; serializeJson(d, out); server.send(200, "application/json", out); }
void handleRoot() { server.send_P(200, "text/html; charset=utf-8", INDEX_HTML); }

void handleDevices() {
  DynamicJsonDocument d(4096); d["ok"] = true; d["sd"] = sdReady;
  JsonArray a = d.createNestedArray("devices");
  if (sdReady) {
    File dir = SD.open(DEV_DIR);
    if (dir) { File f = dir.openNextFile(); while (f) {
      if (!f.isDirectory()) {
        DynamicJsonDocument one(4096);
        if (deserializeJson(one, f) == DeserializationError::Ok) {
          JsonObject o = a.createNestedObject(); o["id"] = String(f.name()).substring(String(f.name()).lastIndexOf('/') + 1, String(f.name()).lastIndexOf('.'));
          o["name"] = one["name"] | "Device";
        }
      }
      f.close(); f = dir.openNextFile();
    } dir.close(); }
  }
  sendDoc(d);
}
void handleDevice() {
  if (!sdReady) return sendError(503, "SD-карта недоступна");
  String id = server.arg("id"); if (!id.length()) return sendError(400, "Нет id устройства");
  DynamicJsonDocument d(12000); if (!readJsonFile(devicePath(id), d)) return sendError(404, "Устройство не найдено");
  d["ok"] = true; sendDoc(d);
}
void handleCreateDevice() {
  if (!sdReady) return sendError(503, "SD-карта недоступна");
  DynamicJsonDocument in(1024); if (deserializeJson(in, server.arg("plain"))) return sendError(400, "Неверный JSON");
  String name = in["name"] | ""; if (!name.length()) return sendError(400, "Нет имени");
  String id = safeId(name); String path = devicePath(id); if (SD.exists(path)) return sendError(409, "Устройство уже существует");
  DynamicJsonDocument d(2048); d["name"] = name; d["id"] = id; d.createNestedArray("buttons");
  if (!writeJsonFile(path, d)) return sendError(500, "Не удалось записать файл");
  DynamicJsonDocument out(256); out["ok"] = true; out["id"] = id; sendDoc(out);
}
void handleLearnStart() { learning = true; captured = false; lastCaptureJson = ""; learnStarted = millis(); irrecv.enableIRIn(); DynamicJsonDocument d(128); d["ok"] = true; sendDoc(d); }
void handleLearnStatus() { DynamicJsonDocument d(1024); d["ok"] = true; d["captured"] = captured; d["info"] = lastCaptureInfo; sendDoc(d); }
void captureLoop() {
  if (!learning || captured) return;
  if (millis() - learnStarted > 25000) { learning = false; return; }
  if (irrecv.decode(&results)) {
    const uint16_t count = results.rawlen > 1 ? results.rawlen - 1 : 0;
    DynamicJsonDocument d(12000);
    d["type"] = "raw"; d["frequency"] = 38000;
    JsonArray raw = d.createNestedArray("rawData");
    for (uint16_t i = 1; i <= count; i++) {
      uint32_t usec = (uint32_t)results.rawbuf[i] * kRawTick;
      if (usec > 0 && usec < 65535) raw.add((uint16_t)usec);
    }
    String out; serializeJson(d, out);
    if (count > 5 && out.length()) {
      lastCaptureJson = out; captured = true; learning = false;
      lastCaptureInfo = String(count) + " интервалов · " + typeToString(results.decode_type) + " · RAW";
    }
    irrecv.resume();
  }
}
void handleLearnSave() {
  if (!sdReady) return sendError(503, "SD-карта недоступна");
  if (!captured || !lastCaptureJson.length()) return sendError(400, "Сначала обучи сигнал");
  DynamicJsonDocument in(1024); if (deserializeJson(in, server.arg("plain"))) return sendError(400, "Неверный JSON");
  String dev = in["device"] | ""; String name = in["name"] | "";
  if (!dev.length() || !name.length()) return sendError(400, "Не хватает device или name");
  DynamicJsonDocument d(14000); if (!readJsonFile(devicePath(dev), d)) return sendError(404, "Устройство не найдено");
  JsonArray buttons = d["buttons"].as<JsonArray>();
  DynamicJsonDocument signal(12000); deserializeJson(signal, lastCaptureJson);
  JsonObject b = buttons.createNestedObject(); b["id"] = safeId(name); b["name"] = name; b["type"] = "raw"; b["frequency"] = signal["frequency"] | 38000; b["rawData"] = signal["rawData"];
  if (!writeJsonFile(devicePath(dev), d)) return sendError(500, "Ошибка записи на SD");
  DynamicJsonDocument out(128); out["ok"] = true; sendDoc(out);
}
void handleSend() {
  if (!sdReady) return sendError(503, "SD-карта недоступна");
  DynamicJsonDocument in(1024); if (deserializeJson(in, server.arg("plain"))) return sendError(400, "Неверный JSON");
  String dev = in["device"] | ""; String button = in["button"] | "";
  DynamicJsonDocument d(14000); if (!readJsonFile(devicePath(dev), d)) return sendError(404, "Устройство не найдено");
  JsonArray arr = d["buttons"].as<JsonArray>();
  for (JsonObject b : arr) {
    if ((String)(b["id"] | "") == button) {
      JsonArray raw = b["rawData"].as<JsonArray>(); if (raw.isNull() || raw.size() < 6) return sendError(400, "В кнопке нет RAW-данных");
      static uint16_t timings[1024]; uint16_t n = 0;
      for (JsonVariant v : raw) { if (n >= 1024) break; uint32_t x = v.as<uint32_t>(); timings[n++] = (uint16_t)min(x, 65535UL); }
      uint16_t freq = b["frequency"] | 38000;
      irsend.sendRaw(timings, n, freq); DynamicJsonDocument out(128); out["ok"] = true; sendDoc(out); return;
    }
  }
  sendError(404, "Кнопка не найдена");
}
void handleFiles() {
  DynamicJsonDocument d(4096); d["ok"] = true; JsonArray a = d.createNestedArray("files");
  if (sdReady) { File dir = SD.open(DEV_DIR); if (dir) { File f = dir.openNextFile(); while (f) { if (!f.isDirectory()) a.add(String(f.name()).substring(String(f.name()).lastIndexOf('/') + 1)); f.close(); f = dir.openNextFile(); } dir.close(); } }
  sendDoc(d);
}
void handleUpload() {
  if (!sdReady) return;
  HTTPUpload &u = server.upload();
  static File uploadFile;

  if (u.status == UPLOAD_FILE_START) {
    String original = String(u.filename);
    int dot = original.lastIndexOf('.');
    String base = dot > 0 ? original.substring(0, dot) : original;
    uploadedName = safeId(base) + ".json";
    uploadedPath = String(UPLOAD_DIR) + "/" + uploadedName;

    if (SD.exists(uploadedPath)) SD.remove(uploadedPath);
    uploadFile = SD.open(uploadedPath, FILE_WRITE);
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (uploadFile) uploadFile.write(u.buf, u.currentSize);
  } else if (u.status == UPLOAD_FILE_END) {
    if (uploadFile) uploadFile.close();
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    if (uploadFile) uploadFile.close();
    if (uploadedPath.length() && SD.exists(uploadedPath)) SD.remove(uploadedPath);
    uploadedPath = "";
    uploadedName = "";
  }
}

void handleUploadDone() {
  if (!sdReady) return sendError(503, "SD-карта недоступна");
  if (!uploadedPath.length() || !SD.exists(uploadedPath))
    return sendError(400, "Файл не загружен");

  String device = server.arg("device");
  if (!device.length())
    return sendError(400, "Сначала выбери устройство-пульт");

  DynamicJsonDocument signal(14000);
  File f = SD.open(uploadedPath, FILE_READ);
  if (!f) return sendError(500, "Не удалось открыть загруженный файл");
  DeserializationError err = deserializeJson(signal, f);
  f.close();

  if (err || !signal["rawData"].is<JsonArray>() || signal["rawData"].as<JsonArray>().size() < 6)
    return sendError(400, "Неверный JSON: нужны name и массив rawData минимум из 6 значений");

  String name = signal["name"] | uploadedName.substring(0, uploadedName.lastIndexOf('.'));
  if (!name.length()) name = "Imported signal";

  DynamicJsonDocument d(14000);
  if (!readJsonFile(devicePath(device), d))
    return sendError(404, "Устройство-пульт не найдено");

  JsonArray buttons = d["buttons"].as<JsonArray>();
  String buttonId = safeId(name);
  for (JsonObject existing : buttons) {
    if ((String)(existing["id"] | "") == buttonId)
      return sendError(409, "Кнопка с таким именем уже существует");
  }

  JsonObject b = buttons.createNestedObject();
  b["id"] = buttonId;
  b["name"] = name;
  b["type"] = "raw";
  b["frequency"] = signal["frequency"] | 38000;
  b["rawData"] = signal["rawData"];

  if (!writeJsonFile(devicePath(device), d))
    return sendError(500, "Не удалось сохранить кнопку в файл устройства");

  DynamicJsonDocument out(256);
  out["ok"] = true;
  out["file"] = uploadedName;
  out["device"] = device;
  out["button"] = name;
  sendDoc(out);
}

void setup() {
  Serial.begin(115200); delay(300);
  irsend.begin(); irrecv.enableIRIn();
  SPI.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
  sdReady = SD.begin(SD_CS_PIN, SPI, 20000000);
  if (sdReady) {
    SD.mkdir(ROOT_DIR); SD.mkdir(DEV_DIR); SD.mkdir(UPLOAD_DIR);
    Serial.println("SD ready");
  } else Serial.println("SD init failed - check wiring/format FAT32");
  WiFi.mode(WIFI_AP); WiFi.softAP(AP_SSID, AP_PASS);
  Serial.print("AP IP: "); Serial.println(WiFi.softAPIP());
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/devices", HTTP_GET, handleDevices);
  server.on("/api/device", HTTP_GET, handleDevice);
  server.on("/api/device/create", HTTP_POST, handleCreateDevice);
  server.on("/api/learn/start", HTTP_POST, handleLearnStart);
  server.on("/api/learn/status", HTTP_GET, handleLearnStatus);
  server.on("/api/learn/save", HTTP_POST, handleLearnSave);
  server.on("/api/send", HTTP_POST, handleSend);
  server.on("/api/files", HTTP_GET, handleFiles);
  server.on("/api/upload", HTTP_POST, handleUploadDone, handleUpload);
  server.begin(); Serial.println("IR Remote server started");
}
void loop() { server.handleClient(); captureLoop(); delay(1); }
