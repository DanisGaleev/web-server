/*
 * ╔══════════════════════════════════════════════════╗
 * ║   ЭКОХАК — ESP32 Field Sample Management         ║
 * ║                                                  ║
 * ║   WiFi AP : "Ecohak"   Pass: "ecohak2026"       ║
 * ║   URL     : http://192.168.4.1                  ║
 * ╚══════════════════════════════════════════════════╝
 *
 * Хранилище данных:
 *   Используется статический массив структур в ОЗУ,
 *   который имитирует чтение/запись с SD-карты.
 *   Данные живут до перезагрузки. При подключении
 *   реального SD-модуля замени SD_write() / SD_delete()
 *   на операции с файлом (SD.open / File.print и т.д.).
 *
 * Необходимые библиотеки (platformio.ini lib_deps):
 *   ESPAsyncWebServer-esphome
 *   AsyncTCP-esphome
 *   ArduinoJson @ ^7
 *   QRCode @ 0.0.1          ; by Richard Moore / ricmoo
 *
 * index.html грузится из LittleFS:
 *   PlatformIO : pio run -t uploadfs
 *   Arduino IDE: Tools → Upload LittleFS Data Sketch Files
 */

#include <Arduino.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <AsyncJson.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include "qrcode.h"

// ══════════════════════════════════════════════════════
//  КОНФИГУРАЦИЯ
// ══════════════════════════════════════════════════════

#define AP_SSID      "Ecohak"
#define AP_PASS      "ecohak2026"
#define AP_CHANNEL   1
#define AP_HIDDEN    0
#define AP_MAX_CONN  4

const IPAddress AP_IP(192, 168, 4, 1);
const IPAddress AP_SUBNET(255, 255, 255, 0);

#define SERVER_PORT  80
#define MAX_SAMPLES  256   // максимум записей в ОЗУ

// Принтер Serial2 (ESC-POS / ZPL)
#define PRINTER_BAUD 9600
#define PRINTER_RX   16
#define PRINTER_TX   17


// ══════════════════════════════════════════════════════
//  СТРУКТУРА ПРОБЫ
// ══════════════════════════════════════════════════════

struct Sample {
  char id[12];
  char date[12];    // YYYY-MM-DD
  char time_[10];   // HH:MM:SS
  char temp[8];     // "21.0"
  char lat[14];
  char lon[14];
  char note[128];
  bool used;        // слот занят?
};


// ══════════════════════════════════════════════════════
//  «SD-КАРТА» В ОЗУ
//  Эти функции и есть вся «база данных».
//  При переходе на физический SD — заменить тело
//  функций на файловые операции, интерфейс не меняется.
// ══════════════════════════════════════════════════════

static Sample MEM[MAX_SAMPLES];
static int    MEM_count   = 0;
static int    id_counter  = 0;   // автоинкремент ID

/* Найти индекс слота по строковому ID. -1 если нет. */
int SD_find(const char* id) {
  for (int i = 0; i < MAX_SAMPLES; i++)
    if (MEM[i].used && strcmp(MEM[i].id, id) == 0) return i;
  return -1;
}

/* Найти пустой слот. -1 если нет места. */
int SD_freeSlot() {
  for (int i = 0; i < MAX_SAMPLES; i++)
    if (!MEM[i].used) return i;
  return -1;
}

/* Записать / обновить пробу. */
bool SD_write(const Sample& s) {
  int idx = SD_find(s.id);
  if (idx < 0) {
    idx = SD_freeSlot();
    if (idx < 0) { Serial.println("[SD] Нет свободных слотов!"); return false; }
    MEM_count++;
  }
  MEM[idx]      = s;
  MEM[idx].used = true;
  Serial.printf("[SD] write  id=%-5s  slot=%d\n", s.id, idx);
  return true;
}

/* Удалить пробу. */
bool SD_delete(const char* id) {
  int idx = SD_find(id);
  if (idx < 0) return false;
  MEM[idx].used = false;
  MEM_count--;
  Serial.printf("[SD] delete id=%s\n", id);
  return true;
}

/* Удалить все пробы. */
void SD_deleteAll() {
  for (int i = 0; i < MAX_SAMPLES; i++) MEM[i].used = false;
  MEM_count = 0;
  Serial.println("[SD] deleteAll");
}

/* Следующий числовой ID. */
String SD_nextId() { return String(++id_counter); }

/* Sample → JsonObject */
void SD_toJson(const Sample& s, JsonObject obj) {
  obj["id"]   = s.id;
  obj["date"] = s.date;
  obj["time"] = s.time_;
  obj["temp"] = s.temp;
  obj["lat"]  = s.lat;
  obj["lon"]  = s.lon;
  obj["note"] = s.note;
}

/* JsonObject → Sample */
void SD_fromJson(JsonObject body, Sample& s, const char* forcedId = nullptr) {
  String newId = forcedId ? forcedId
               : (body["id"].is<String>() ? body["id"].as<String>() : SD_nextId());
  strlcpy(s.id,    newId.c_str(),                         sizeof(s.id));
  strlcpy(s.date,  body["date"]  | "2026-03-12",          sizeof(s.date));
  strlcpy(s.time_, body["time"]  | "00:00:00",            sizeof(s.time_));
  strlcpy(s.temp,  body["temp"]  | "0",                   sizeof(s.temp));
  strlcpy(s.lat,   body["lat"]   | "0",                   sizeof(s.lat));
  strlcpy(s.lon,   body["lon"]   | "0",                   sizeof(s.lon));
  strlcpy(s.note,  body["note"]  | "",                    sizeof(s.note));
  s.used = true;
}


// ══════════════════════════════════════════════════════
//  МОК-ДАННЫЕ  (имитация «прочитали с SD при старте»)
// ══════════════════════════════════════════════════════

void loadMockData() {
  struct E { const char *id,*date,*time,*temp,*lat,*lon,*note; };
  static const E rows[] = {
    {"322","2026-03-12","17:11","21.3","37.8421","-122.3167",""},
    {"321","2026-03-12","15:43","20.8","37.8490","-122.3200","Мутная вода"},
    {"320","2026-03-12","14:22","22.1","37.8312","-122.3100",""},
    {"319","2026-03-11","12:05","19.6","37.8250","-122.3050",""},
    {"318","2026-03-11","10:30","18.9","37.8150","-122.2900",""},
    {"317","2026-03-11","09:15","17.4","37.8100","-122.2850","Запах сероводорода"},
    {"316","2026-03-10","16:00","20.0","37.8050","-122.2800",""},
    {"315","2026-03-10","13:20","19.2","37.7990","-122.2750",""},
  };
  for (auto& e : rows) {
    Sample s{};
    strlcpy(s.id,    e.id,   sizeof(s.id));
    strlcpy(s.date,  e.date, sizeof(s.date));
    strlcpy(s.time_, e.time, sizeof(s.time_));
    strlcpy(s.temp,  e.temp, sizeof(s.temp));
    strlcpy(s.lat,   e.lat,  sizeof(s.lat));
    strlcpy(s.lon,   e.lon,  sizeof(s.lon));
    strlcpy(s.note,  e.note, sizeof(s.note));
    s.used = true;
    SD_write(s);
    int n = atoi(e.id);
    if (n > id_counter) id_counter = n;
  }
  Serial.printf("[SD] Мок-данные загружены: %d записей\n", MEM_count);
}


// ══════════════════════════════════════════════════════
//  HTTP СЕРВЕР
// ══════════════════════════════════════════════════════

AsyncWebServer server(SERVER_PORT);

/* CORS headers */
void cors(AsyncWebServerResponse* r) {
  r->addHeader("Access-Control-Allow-Origin",  "*");
  r->addHeader("Access-Control-Allow-Methods", "GET,POST,PUT,DELETE,OPTIONS");
  r->addHeader("Access-Control-Allow-Headers", "Content-Type");
}

/* Отправить JSON-ответ */
void jsend(AsyncWebServerRequest* req, int code, const String& body) {
  auto* r = req->beginResponse(code, "application/json", body);
  cors(r);
  req->send(r);
}

/* Построить JSON-массив всех проб */
String buildAllJson() {
  DynamicJsonDocument doc(MEM_count * 320 + 64);
  JsonArray arr = doc.to<JsonArray>();
  for (int i = 0; i < MAX_SAMPLES; i++)
    if (MEM[i].used) SD_toJson(MEM[i], arr.createNestedObject());
  String out; serializeJson(arr, out);
  return out;
}


// ══════════════════════════════════════════════════════
//  МАРШРУТЫ
// ══════════════════════════════════════════════════════

// Настройки (только в ОЗУ)
static char cfg_expedition[48] = "ECOHAK-2026";
static char cfg_prefix[16]     = "EXP";

void setupRoutes() {

  // ── index.html ───────────────────────────────────
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    if (LittleFS.exists("/index.html"))
      req->send(LittleFS, "/index.html", "text/html");
    else
      req->send(200, "text/html",
        "<body style='font-family:monospace;padding:30px'>"
        "<h2>Ecohak</h2>"
        "<p>index.html не найден в LittleFS.<br>"
        "Выполни: <code>pio run -t uploadfs</code></p></body>");
  });

  // CORS preflight
  server.on("/*", HTTP_OPTIONS, [](AsyncWebServerRequest* req) {
    auto* r = req->beginResponse(204); cors(r); req->send(r);
  });

  // ── /api/status ───────────────────────────────────
  server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest* req) {
    jsend(req, 200,
      "{\"ok\":true,\"samples\":" + String(MEM_count) +
      ",\"heap\":" + String(ESP.getFreeHeap()) + "}");
  });

  // ── GET /api/samples ──────────────────────────────
  server.on("/api/samples", HTTP_GET, [](AsyncWebServerRequest* req) {
    jsend(req, 200, buildAllJson());
  });

  // ── POST /api/samples — создать пробу ─────────────
  auto* postHandler = new AsyncCallbackJsonWebHandler("/api/samples",
    [](AsyncWebServerRequest* req, JsonVariant& json) {
      JsonObject body = json.as<JsonObject>();
      Sample s{};
      SD_fromJson(body, s);
      if (!SD_write(s)) { jsend(req, 507, "{\"error\":\"storage full\"}"); return; }
      DynamicJsonDocument resp(512);
      SD_toJson(s, resp.to<JsonObject>());
      String out; serializeJson(resp, out);
      jsend(req, 201, out);
    });
  postHandler->setMethod(HTTP_POST);
  server.addHandler(postHandler);

  // ── PUT /api/samples/:id — обновить пробу ─────────
  server.on("^\\/api\\/samples\\/([^\\/]+)$", HTTP_PUT,
    [](AsyncWebServerRequest*) {},       // заглушка (тело в onBody)
    nullptr,
    [](AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t, size_t) {
      String targetId = req->pathArg(0);
      int idx = SD_find(targetId.c_str());
      if (idx < 0) { jsend(req, 404, "{\"error\":\"not found\"}"); return; }

      DynamicJsonDocument doc(512);
      if (deserializeJson(doc, (char*)data, len)) {
        jsend(req, 400, "{\"error\":\"invalid json\"}"); return;
      }
      JsonObject body = doc.as<JsonObject>();
      Sample& s = MEM[idx];
      if (body["id"].is<String>())   strlcpy(s.id,    body["id"].as<String>().c_str(),    sizeof(s.id));
      if (body["date"].is<String>()) strlcpy(s.date,  body["date"].as<String>().c_str(),  sizeof(s.date));
      if (body["time"].is<String>()) strlcpy(s.time_, body["time"].as<String>().c_str(), sizeof(s.time_));
      if (body["temp"].is<String>()) strlcpy(s.temp,  body["temp"].as<String>().c_str(),  sizeof(s.temp));
      if (body["lat"].is<String>())  strlcpy(s.lat,   body["lat"].as<String>().c_str(),   sizeof(s.lat));
      if (body["lon"].is<String>())  strlcpy(s.lon,   body["lon"].as<String>().c_str(),   sizeof(s.lon));
      if (body["note"].is<String>()) strlcpy(s.note,  body["note"].as<String>().c_str(),  sizeof(s.note));

      DynamicJsonDocument resp(512);
      SD_toJson(s, resp.to<JsonObject>());
      String out; serializeJson(resp, out);
      jsend(req, 200, out);
    }
  );

  // ── DELETE /api/samples/all ───────────────────────
  server.on("/api/samples/all", HTTP_DELETE, [](AsyncWebServerRequest* req) {
    SD_deleteAll();
    jsend(req, 200, "{\"ok\":true}");
  });

  // ── DELETE /api/samples/:id ───────────────────────
  server.on("^\\/api\\/samples\\/([^\\/]+)$", HTTP_DELETE,
    [](AsyncWebServerRequest* req) {
      String id = req->pathArg(0);
      jsend(req, SD_delete(id.c_str()) ? 200 : 404,
            SD_find(id.c_str()) < 0 ? "{\"ok\":true}" : "{\"error\":\"not found\"}");
    }
  );

  // ── GET /api/export/csv ───────────────────────────
  server.on("/api/export/csv", HTTP_GET, [](AsyncWebServerRequest* req) {
    String csv = "\xEF\xBB\xBF"
      "ID,Дата,Время,Температура,Широта,Долгота,Заметка\r\n";
    for (int i = 0; i < MAX_SAMPLES; i++) {
      if (!MEM[i].used) continue;
      String note = String(MEM[i].note);
      note.replace("\"","\"\"");
      csv += String(MEM[i].id)   + "," + MEM[i].date  + "," +
             String(MEM[i].time_)+ "," + MEM[i].temp  + "," +
             String(MEM[i].lat)  + "," + MEM[i].lon   +
             ",\"" + note + "\"\r\n";
    }
    auto* r = req->beginResponse(200, "text/csv; charset=utf-8", csv);
    r->addHeader("Content-Disposition", "attachment; filename=\"samples.csv\"");
    cors(r); req->send(r);
  });

  // ── GET /api/export/json ──────────────────────────
  server.on("/api/export/json", HTTP_GET, [](AsyncWebServerRequest* req) {
    String body = "{\"samples\":" + buildAllJson() + "}";
    auto* r = req->beginResponse(200, "application/json", body);
    r->addHeader("Content-Disposition", "attachment; filename=\"samples.json\"");
    cors(r); req->send(r);
  });

  // ── GET /api/settings ─────────────────────────────
  server.on("/api/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
    jsend(req, 200,
      "{\"expedition\":\"" + String(cfg_expedition) +
      "\",\"prefix\":\""   + String(cfg_prefix) +
      "\",\"printerOk\":false}");
  });

  // ── POST /api/settings ────────────────────────────
  auto* cfgHandler = new AsyncCallbackJsonWebHandler("/api/settings",
    [](AsyncWebServerRequest* req, JsonVariant& json) {
      JsonObject b = json.as<JsonObject>();
      if (b["expedition"].is<JsonVariant>())
        strlcpy(cfg_expedition, b["expedition"] | cfg_expedition, sizeof(cfg_expedition));
      if (b["prefix"].is<JsonVariant>())
        strlcpy(cfg_prefix, b["prefix"] | cfg_prefix, sizeof(cfg_prefix));
      jsend(req, 200, "{\"ok\":true}");
    });
  cfgHandler->setMethod(HTTP_POST);
  server.addHandler(cfgHandler);

  // ── POST /api/printer/test ────────────────────────
  server.on("/api/printer/test", HTTP_POST, [](AsyncWebServerRequest* req) {
    Serial2.write(0x1B); Serial2.write(0x40);
    Serial2.println("ECOHAK TEST");
    Serial2.write(0x1D); Serial2.write(0x56); Serial2.write(0x01);
    jsend(req, 200, "{\"ok\":true}");
  });

  // ── POST /api/printer/print ───────────────────────
  auto* printHandler = new AsyncCallbackJsonWebHandler("/api/printer/print",
    [](AsyncWebServerRequest* req, JsonVariant& json) {
      String id = json["id"] | String("");
      if (id.isEmpty()) { jsend(req, 400, "{\"error\":\"id required\"}"); return; }
      int idx = SD_find(id.c_str());
      if (idx < 0) { jsend(req, 404, "{\"error\":\"not found\"}"); return; }
      const Sample& s = MEM[idx];
      Serial2.write(0x1B); Serial2.write(0x40);
      Serial2.write(0x1B); Serial2.write(0x61); Serial2.write(0x01);
      Serial2.write(0x1D); Serial2.write(0x21); Serial2.write(0x11);
      Serial2.println("ID " + String(s.id));
      Serial2.write(0x1D); Serial2.write(0x21); Serial2.write(0x00);
      Serial2.println("T:   " + String(s.temp) + " C");
      Serial2.println("LAT: " + String(s.lat));
      Serial2.println("LON: " + String(s.lon));
      Serial2.println(String(s.date) + " " + String(s.time_) + " UTC");
      if (strlen(s.note)) Serial2.println(String(s.note));
      Serial2.write(0x1D); Serial2.write(0x56); Serial2.write(0x01);
      jsend(req, 200, "{\"ok\":true}");
    });
  printHandler->setMethod(HTTP_POST);
  server.addHandler(printHandler);

  // ── GET /api/qr?data=... → SVG ───────────────────
  server.on("/api/qr", HTTP_GET, [](AsyncWebServerRequest* req) {
    String data = req->hasParam("data") ? req->getParam("data")->value() : "?";
    if (data.length() > 50) data = data.substring(0, 50);

    const int VER = 3, CELL = 6, QUIET = 4;
    QRCode qr;
    uint8_t buf[qrcode_getBufferSize(VER)];
    qrcode_initText(&qr, buf, VER, ECC_MEDIUM, data.c_str());

    int sz = (qr.size + QUIET * 2) * CELL;
    String svg = "<svg xmlns='http://www.w3.org/2000/svg' width='" + String(sz) +
                 "' height='" + String(sz) + "'>"
                 "<rect width='" + String(sz) + "' height='" + String(sz) + "' fill='white'/>";
    for (int y = 0; y < qr.size; y++)
      for (int x = 0; x < qr.size; x++)
        if (qrcode_getModule(&qr, x, y))
          svg += "<rect x='" + String((x+QUIET)*CELL) + "' y='" + String((y+QUIET)*CELL) +
                 "' width='" + String(CELL) + "' height='" + String(CELL) + "' fill='black'/>";
    svg += "</svg>";

    auto* r = req->beginResponse(200, "image/svg+xml", svg);
    r->addHeader("Cache-Control", "max-age=3600");
    cors(r); req->send(r);
  });

  // ── 404 ───────────────────────────────────────────
  server.onNotFound([](AsyncWebServerRequest* req) {
    if (req->method() == HTTP_OPTIONS) {
      auto* r = req->beginResponse(204); cors(r); req->send(r);
    } else {
      jsend(req, 404, "{\"error\":\"not found\"}");
    }
  });
}


// ══════════════════════════════════════════════════════
//  SETUP / LOOP
// ══════════════════════════════════════════════════════

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n╔════════════════════════╗");
  Serial.println("║  ECOHAK  ESP32  BOOT   ║");
  Serial.println("╚════════════════════════╝");

  // LittleFS для index.html
  if (LittleFS.begin(true)) Serial.println("[FS] LittleFS OK");
  else                       Serial.println("[FS] LittleFS ERROR");

  // Инициализируем массив и грузим мок-данные
  memset(MEM, 0, sizeof(MEM));
  loadMockData();

  // WiFi AP
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(AP_IP, AP_IP, AP_SUBNET);
  if (WiFi.softAP(AP_SSID, AP_PASS, AP_CHANNEL, AP_HIDDEN, AP_MAX_CONN))
    Serial.printf("[WiFi] SSID=%-10s  IP=%s\n", AP_SSID, AP_IP.toString().c_str());
  else
    Serial.println("[WiFi] softAP FAILED");

  // ESC-POS принтер
  Serial2.begin(PRINTER_BAUD, SERIAL_8N1, PRINTER_RX, PRINTER_TX);

  // HTTP маршруты
  setupRoutes();
  server.begin();

  Serial.println("─────────────────────────");
  Serial.printf("  http://%s/\n", AP_IP.toString().c_str());
  Serial.println("─────────────────────────");
}

void loop() {
  // AsyncWebServer работает через FreeRTOS-задачи, polling не нужен.
  // Сюда можно добавить чтение реального датчика / GPS / DS18B20.
  delay(10);
}
