#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>

#define WIFI_SSID     "Airbox-Orange2386"
#define WIFI_PASSWORD "5AG26255BU"
#define FB_HOST       "irrigation-95835-default-rtdb.firebaseio.com"
#define FB_AUTH       "REMPLACER_PAR_DATABASE_SECRET"
#define TG_TOKEN      "8671525495:AAHxC5zYs1cGQlX5XlPvmXRwvAH2rp8Rz28"
#define TG_CHATID     "5497648465"

float g_temp  = 0, g_hum = 0;
int   g_soil  = 0;
bool  g_relay = false, g_auto = false;

unsigned long tFB = 0, tTG = 0, tWifi = 0, tPoll = 0;
long   lastUID = -1;   // -1 = pas encore initialisé
char   pendingCmd[32] = "";

// ─────────────────────────────────────────────────────────────
void getTS(char* buf, int len) {
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  snprintf(buf, len, "%04d%02d%02d-%02d%02d%02d",
    t->tm_year+1900, t->tm_mon+1, t->tm_mday,
    t->tm_hour, t->tm_min, t->tm_sec);
}

// ─────────────────────────────────────────────────────────────
// FIREBASE
// ─────────────────────────────────────────────────────────────
void fbPatch(const char* path, const char* body) {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  char url[220];
  snprintf(url, sizeof(url), "https://%s%s.json?auth=%s", FB_HOST, path, FB_AUTH);
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  http.PATCH(body);
  http.end();
}

void fbPut(const char* path, const char* body) {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  char url[220];
  snprintf(url, sizeof(url), "https://%s%s.json?auth=%s", FB_HOST, path, FB_AUTH);
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  http.PUT(body);
  http.end();
}

void fbSetStr(const char* path, const char* val) {
  char buf[80]; snprintf(buf, sizeof(buf), "\"%s\"", val);
  fbPut(path, buf);
}

void fbSetBool(const char* path, bool val) {
  fbPut(path, val ? "true" : "false");
}

String fbGet(const char* path) {
  if (WiFi.status() != WL_CONNECTED) return "DONE";
  HTTPClient http;
  char url[220];
  snprintf(url, sizeof(url), "https://%s%s.json?auth=%s", FB_HOST, path, FB_AUTH);
  http.begin(url);
  int code = http.GET();
  String res = (code == 200) ? http.getString() : "DONE";
  http.end();
  res.trim();
  if (res.startsWith("\"") && res.endsWith("\""))
    res = res.substring(1, res.length() - 1);
  return res;
}

// ─────────────────────────────────────────────────────────────
// TELEGRAM ENVOI
// ─────────────────────────────────────────────────────────────
void sendTG(const char* msg) {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  char url[128];
  snprintf(url, sizeof(url),
    "https://api.telegram.org/bot%s/sendMessage", TG_TOKEN);
  http.begin(url);
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  char body[256];
  snprintf(body, sizeof(body), "chat_id=%s&text=%s", TG_CHATID, msg);
  int code = http.POST(body);
  Serial.print(F("[TG] send=")); Serial.println(code);
  http.end();
}

// ─────────────────────────────────────────────────────────────
// TELEGRAM POLLING — CORRECTION lastUID
// ─────────────────────────────────────────────────────────────
void pollTelegram() {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  char url[180];

  // ÉTAPE 1 : premier appel → récupérer le dernier update_id connu
  // pour ignorer tous les anciens messages et écouter seulement
  // les nouveaux messages envoyés APRÈS le démarrage de l'ESP32
  if (lastUID == -1) {
    snprintf(url, sizeof(url),
      "https://api.telegram.org/bot%s/getUpdates?timeout=1&offset=-1",
      TG_TOKEN);
    http.begin(url);
    http.setTimeout(6000);
    if (http.GET() == 200) {
      String p = http.getString();
      http.end();
      StaticJsonDocument<512> d;
      if (!deserializeJson(d, p)) {
        JsonArray arr = d["result"].as<JsonArray>();
        if (arr.size() > 0)
          lastUID = arr[arr.size()-1]["update_id"] | 0L;
        else
          lastUID = 0;
        Serial.print(F("[TG] Init lastUID=")); Serial.println(lastUID);
      }
    } else {
      http.end();
    }
    return; // attendre prochain cycle
  }

  // ÉTAPE 2 : polling normal avec offset = lastUID+1
  snprintf(url, sizeof(url),
    "https://api.telegram.org/bot%s/getUpdates?timeout=1&offset=%ld",
    TG_TOKEN, lastUID + 1);
  http.begin(url);
  http.setTimeout(6000);
  int code = http.GET();
  if (code != 200) {
    Serial.print(F("[TG] err=")); Serial.println(code);
    http.end(); return;
  }

  String payload = http.getString();
  http.end();
  Serial.print(F("[TG] len=")); Serial.println(payload.length());

  StaticJsonDocument<128> filter;
  JsonObject f0 = filter["result"].createNestedObject();
  f0["update_id"] = true;
  f0["message"]["chat"]["id"] = true;
  f0["message"]["text"] = true;

  StaticJsonDocument<1024> doc;
  if (deserializeJson(doc, payload, DeserializationOption::Filter(filter))) return;

  JsonArray results = doc["result"].as<JsonArray>();
  Serial.print(F("[TG] updates=")); Serial.println(results.size());

  for (JsonObject upd : results) {
    long uid = upd["update_id"] | 0L;
    if (uid <= lastUID) continue;
    lastUID = uid;

    String cid = upd["message"]["chat"]["id"].as<String>();
    cid.trim();
    Serial.print(F("[TG] cid=")); Serial.println(cid);
    if (cid != String(TG_CHATID)) continue;

    String raw = upd["message"]["text"].as<String>();
    raw.trim(); raw.toLowerCase();
    Serial.print(F("[TG] msg=")); Serial.println(raw);

    if      (raw.indexOf("allum") >= 0 || raw.indexOf("on") >= 0 && raw.indexOf("off") < 0 && raw.indexOf("auto") < 0 && raw.indexOf("manuel") < 0)
      strlcpy(pendingCmd,"RELAY_ON", sizeof(pendingCmd));
    else if (raw.indexOf("eteindre") >= 0 || raw.indexOf("éteindre") >= 0 || (raw.indexOf("off") >= 0 && raw.indexOf("auto") < 0 && raw.indexOf("manuel") < 0))
      strlcpy(pendingCmd,"RELAY_OFF",sizeof(pendingCmd));
    else if (raw.indexOf("automatique") >= 0 || raw.indexOf("auto") >= 0 && raw.indexOf("off") < 0 && raw.indexOf("manuel") < 0)
      strlcpy(pendingCmd,"AUTO_ON",  sizeof(pendingCmd));
    else if (raw.indexOf("manuel") >= 0 || raw.indexOf("manu") >= 0 || (raw.indexOf("auto") >= 0 && raw.indexOf("off") >= 0))
      strlcpy(pendingCmd,"AUTO_OFF", sizeof(pendingCmd));
    else if (raw.indexOf("status") >= 0 || raw.indexOf("etat") >= 0 || raw.indexOf("état") >= 0)
      strlcpy(pendingCmd,"STATUS",   sizeof(pendingCmd));
    else if (raw.indexOf("aide") >= 0 || raw.indexOf("menu") >= 0 || raw == "/start" || raw == "/help")
      sendTG("Commandes:\n/on - Pompe ON\n/off - Pompe OFF\n/status - Etat\n/auto_on - Mode auto\n/auto_off - Mode manuel");
  }
}

// ─────────────────────────────────────────────────────────────
// LECTURE UNO
// ─────────────────────────────────────────────────────────────
void readUNO() {
  if (!Serial2.available()) return;
  char buf[96];
  int len = Serial2.readBytesUntil('\n', buf, sizeof(buf)-1);
  buf[len] = '\0';
  Serial.print(F("[RAW UNO] len=")); Serial.print(len);
  Serial.print(F(" data=")); Serial.println(buf);
  if (len < 5) return;

  StaticJsonDocument<128> doc;
  if (deserializeJson(doc, buf)) {
    Serial.print(F("[JSON ERR] ")); Serial.println(buf);
    return;
  }
  if (!doc.containsKey("t")) return;

  g_temp  = doc["t"] | 0.0f;
  g_hum   = doc["h"] | 0.0f;
  g_soil  = doc["s"] | 0;
  g_relay = ((int)(doc["r"] | 0)) == 1;
  g_auto  = ((int)(doc["a"] | 0)) == 1;

  char ts[20]; getTS(ts, sizeof(ts));

  char body[128];
  snprintf(body, sizeof(body),
    "{\"temperature\":%.1f,\"humidity\":%.1f,\"soilMoisture\":%d}",
    g_temp, g_hum, g_soil);
  fbPatch("/sensors", body);

  snprintf(body, sizeof(body), "{\"state\":%s}", g_relay?"true":"false");
  fbPatch("/relay", body);

  snprintf(body, sizeof(body),
    "{\"autoMode\":%s,\"lastSeen\":\"%s\",\"status\":\"online\"}",
    g_auto?"true":"false", ts);
  fbPatch("/system", body);

  Serial.printf("[UNO] T=%.1f H=%.1f S=%d R=%s\n",
    g_temp, g_hum, g_soil, g_relay?"ON":"OFF");
}

// ─────────────────────────────────────────────────────────────
// COMMANDES FIREBASE
// ─────────────────────────────────────────────────────────────
void pollFbCommands() {
  String relay = fbGet("/commands/relay");
  Serial.print(F("[FB] relay=")); Serial.println(relay);
  if (relay=="ON")  { strlcpy(pendingCmd,"RELAY_ON", sizeof(pendingCmd)); fbSetStr("/commands/relay","DONE"); }
  if (relay=="OFF") { strlcpy(pendingCmd,"RELAY_OFF",sizeof(pendingCmd)); fbSetStr("/commands/relay","DONE"); }

  String am = fbGet("/commands/autoMode");
  Serial.print(F("[FB] auto=")); Serial.println(am);
  if (am=="ON")  { strlcpy(pendingCmd,"AUTO_ON", sizeof(pendingCmd)); fbSetStr("/commands/autoMode","DONE"); }
  if (am=="OFF") { strlcpy(pendingCmd,"AUTO_OFF",sizeof(pendingCmd)); fbSetStr("/commands/autoMode","DONE"); }
}

// ─────────────────────────────────────────────────────────────
void sendToUNO(const char* cmd) {
  Serial.print(F("[->UNO] ")); Serial.println(cmd);
  Serial2.println(cmd);
  unsigned long t = millis() + 4000;
  while (millis() < t) {
    if (Serial2.available()) {
      char ack[32];
      int n = Serial2.readBytesUntil('\n', ack, 31); ack[n]='\0';
      Serial.print(F("[ACK] ")); Serial.println(ack);
      if (!strncmp(ack,"ACK:",4)) { fbSetStr("/relay/ack",ack); return; }
    }
    delay(10);
  }
  Serial.println(F("[TIMEOUT]"));
}

void sendStatus() {
  char msg[160];
  snprintf(msg, sizeof(msg),
    "T:%.1fC H:%.1f%% Sol:%d%% Pompe:%s Auto:%s",
    g_temp, g_hum, g_soil,
    g_relay?"ON":"OFF", g_auto?"ON":"OFF");
  sendTG(msg);
}

void execCmd(const char* cmd) {
  Serial.print(F("[EXEC] ")); Serial.println(cmd);
  if      (!strcmp(cmd,"RELAY_ON"))  { sendToUNO("CMD:RELAY_ON");  sendTG("Pompe ON"); }
  else if (!strcmp(cmd,"RELAY_OFF")) { sendToUNO("CMD:RELAY_OFF"); sendTG("Pompe OFF"); }
  else if (!strcmp(cmd,"AUTO_ON"))   { sendToUNO("CMD:AUTO_ON");   sendTG("Mode auto ON"); }
  else if (!strcmp(cmd,"AUTO_OFF"))  { sendToUNO("CMD:AUTO_OFF");  sendTG("Mode auto OFF"); }
  else if (!strcmp(cmd,"STATUS"))    { sendStatus(); }
  else if (!strncmp(cmd,"THRESHOLD:",10)) {
    char u[32]; snprintf(u,sizeof(u),"CMD:THRESHOLD:%s",cmd+10);
    sendToUNO(u);
  }
}

// ─────────────────────────────────────────────────────────────
void pushHistory() {
  char ts[20]; getTS(ts, sizeof(ts));
  char date[9], hr[7];
  strncpy(date,ts,8); date[8]='\0';
  strncpy(hr,ts+9,6); hr[6]='\0';
  char path[48], body[160];
  snprintf(path,sizeof(path),"/history/%s/%s",date,hr);
  snprintf(body,sizeof(body),
    "{\"t\":%.1f,\"h\":%.1f,\"s\":%d,\"r\":\"%s\",\"a\":%s,\"ts\":\"%s\"}",
    g_temp,g_hum,g_soil,
    g_relay?"ON":"OFF",g_auto?"true":"false",ts);
  fbPut(path,body);
}

// ─────────────────────────────────────────────────────────────
void connectWiFi() {
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print(F("[WiFi]"));
  for (int i=0; i<30 && WiFi.status()!=WL_CONNECTED; i++) {
    delay(500); Serial.print('.');
  }
  if (WiFi.status()==WL_CONNECTED) {
    Serial.print(F("OK IP=")); Serial.println(WiFi.localIP());
  } else {
    Serial.println(F("FAIL"));
  }
}

// ─────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  Serial2.begin(4800, SERIAL_8N1, 16, 17);
  Serial.println(F("=== Irrigation ESP32 ==="));
  connectWiFi();
  configTime(3600, 0, "pool.ntp.org");
  delay(2000);

  fbSetStr("/system/status",     "online");
  fbSetStr("/system/device",     "ESP32");
  fbSetBool("/relay/state",      false);
  fbSetStr("/commands/relay",    "DONE");
  fbSetStr("/commands/autoMode", "DONE");
  fbPatch("/sensors",
    "{\"temperature\":0,\"humidity\":0,\"soilMoisture\":0}");

  sendTG("Systeme demarre - Pompe OFF");
}

void loop() {
  unsigned long now = millis();
  readUNO();
  if (now-tTG   >= 3000)  { tTG   = now; pollTelegram();   }
  if (now-tFB   >= 60000) { tFB   = now; pushHistory();    }
  if (now-tPoll >= 5000)  { tPoll = now; pollFbCommands(); }
  if (now-tWifi >= 20000) { tWifi = now;
    if (WiFi.status()!=WL_CONNECTED) connectWiFi(); }
  if (pendingCmd[0]!='\0') {
    execCmd(pendingCmd);
    pendingCmd[0]='\0';
  }
}
