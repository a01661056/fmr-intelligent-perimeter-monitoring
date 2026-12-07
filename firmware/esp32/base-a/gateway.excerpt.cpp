// Source excerpts from FMR_BaseA_ESP32_V7.ino (Full V7).
// Original blocks are listed by source line. This file is for reading.

// Original source header (lines 1-22)
/*
  FMR - BASE A : BLE (central de 3 nodos) + WiFi Tec + Firebase
  FASE 2a: publica el estado de los nodos en /devices/nodoN
  FASE 2b: lee /commands, despacha por BLE y publica acknowledged/completed/failed

  - BLE: igual que FMR_BaseA_BLE (3 nodos, comandos por Serial: "<nodo> <accion>").
  - WiFi WPA2-Enterprise + login de Firebase Auth + REST: igual que FMR_BaseA_firebase_auth.
  - Las peticiones HTTPS se hacen en una TAREA APARTE, para que BLE nunca espere a Firebase.
  - La telemetria se publica con un PATCH por nodo.

  CAMBIOS DE ESTA VERSION
  1) Conexion HTTPS persistente (keep-alive) con la Realtime Database: ya no se hace
     un handshake TLS por cada peticion. El heartbeat restaura el socket al fallar.
  2) Escaneo BLE por ciclos (intervalo 160 / ventana 30) para dejarle radio al WiFi.
  3) Fase 2b: GET de los ultimos comandos, validacion, PATCH acknowledged,
     C,<cmdId>,<accion> por BLE, y PATCH completed/failed segun el ACK.
     Toda escritura BLE sigue ocurriendo en loop(); la tarea de Firebase solo
     encola trabajos y publica resultados.

  Credenciales: usa el mismo secrets.h que ya llenaste (copialo a esta carpeta). No subir a Git.
  Librerias: NimBLE-Arduino 2.3.9, ArduinoJson 7.x
*/

// Persistent RTDB TLS transport (lines 221-412)
// The core clears the bundle callback when a socket closes. Restore it
// on each RTDB handshake and require certificate and hostname verification.
std::atomic<bool> bleRunning{false};
std::atomic<bool> beamWriteActive{false};
portMUX_TYPE advertiseMux=portMUX_INITIALIZER_UNLOCKED;

class RtdbClient : public WiFiClientSecure {
public:
  RtdbClient() { mbedtls_ssl_session_init(&session); }
  ~RtdbClient() { mbedtls_ssl_session_free(&session); }

  bool allowConnect = false;

  int connect(const char* host, uint16_t port, int32_t timeout) override {
    if (!allowConnect || beamWriteActive.load()) return 0;
    const auto heapBefore=ESP.getFreeHeap(),blockBefore=ESP.getMaxAllocHeap();
    setHandshakeTimeout(3);
    setCACert(FMR_RTDB_ISSUERS);
    int connected = openVerified(host, port, timeout);
    if (!connected && handshakeError == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
      setCACert(nullptr);
      _use_ca_bundle = true;
      sslclient->bundle_attach_cb = &attachBundle;
      connected = openVerified(host, port, timeout);
      _use_ca_bundle = false;
    }
    Serial.printf("[TLS] RTDB sesion nueva %s heap=%lu->%lu maxBlock=%lu->%lu\n",
                  connected?"OK":"fallo",heapBefore,ESP.getFreeHeap(),blockBefore,ESP.getMaxAllocHeap());
    return connected;
  }

private:
  mbedtls_ssl_session session{};
  char sessionHost[96]{};
  uint16_t sessionPort = 0;
  uint32_t sessionAt = 0;
  int handshakeError = 0;

  int openVerified(const char* host, uint16_t port, int32_t timeout) {
    setPlainStart();
    const int opened = WiFiClientSecure::connect(host, port, timeout);
    _stillinPlainStart = false;
    if (!opened) {
      char ignored[1]{};
      handshakeError = lastError(ignored, sizeof ignored);
      return 0;
    }

    const bool canResume = sessionPort == port && !strcmp(sessionHost, host) &&
                           millis() - sessionAt < 15UL * 60 * 1000;
    const bool offered = canResume && mbedtls_ssl_set_session(&sslclient->ssl_ctx, &session) == 0;
    int result = ssl_starttls_handshake(sslclient.get());
    if (result >= 0 && mbedtls_ssl_get_verify_result(&sslclient->ssl_ctx) != 0) {
      result = MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
    }
    sslclient->last_error = handshakeError = result;
    if (result < 0) {
      stop();
      return 0;
    }

    // Save only after an authenticated handshake, and keep the ticket in RAM.
    if (strlen(host) < sizeof sessionHost && (!offered || ESP.getFreeHeap() >= 12000)) {
      mbedtls_ssl_session next;
      mbedtls_ssl_session_init(&next);
      if (mbedtls_ssl_get_session(&sslclient->ssl_ctx, &next) == 0) {
        mbedtls_ssl_session_free(&session);
        session = next;
        snprintf(sessionHost, sizeof sessionHost, "%s", host);
        sessionPort = port;
        sessionAt = millis();
      } else {
        mbedtls_ssl_session_free(&next);
      }
    }
    Serial.printf("[TLS] cache RTDB %s TX=%d\n",offered?"ofrecida":"sesion completa",
      mbedtls_ssl_get_max_out_record_payload(&sslclient->ssl_ctx));
    return 1;
  }

  static esp_err_t attachBundle(void* conf) {
    mbedtls_ssl_conf_authmode(static_cast<mbedtls_ssl_config*>(conf), MBEDTLS_SSL_VERIFY_REQUIRED);
    return esp_crt_bundle_attach(conf);
  }
};

// Una peticion HTTPS suelta (login / renovacion). Nunca imprime la URL (puede llevar el token).
int httpsCall(const String& method, const String& url, const String& contentType,
              const String& body, String* resp) {
  if (WiFi.status() != WL_CONNECTED) return -1;

  WiFiClientSecure client;
  client.setCACert(FMR_AUTH_CA);
  client.setHandshakeTimeout(4);

  HTTPClient http;
  if (!http.begin(client, url)) return -2;
  http.setConnectTimeout(RTDB_CONNECT_TIMEOUT_MS);
  http.setTimeout(6000);
  if (contentType.length()) http.addHeader("Content-Type", contentType);

  int code;
  if (method == "GET") code = http.GET();
  else                 code = http.sendRequest(method.c_str(), body);

  if (code < 0) {
    char err[96] = {};
    int tls = client.lastError(err, sizeof err);
    if (tls < 0) Serial.printf("[TLS] Auth: %d %s\n", tls, err);
  }
  if (resp && code > 0) *resp = http.getString();
  http.end();
  return code;
}

// Peticion a la Realtime Database por una conexion TLS PERSISTENTE.
// Evita un handshake por peticion (la causa mas probable de los timeouts).
// Solo la usa la tarea de Firebase.
RtdbClient dbClient;
HTTPClient dbHttp;
std::atomic<bool> rtdbReconnectRequested{false};
uint32_t rtdbRetryAt = 0;
constexpr int RTDB_DEFERRED = -126;

class ResponseDrain final : public Stream {
public:
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  size_t write(uint8_t) override { return 1; }
  size_t write(const uint8_t*, size_t size) override { return size; }
};

int dbCall(const String& method, const String& url, const String& body, String* resp,
           bool allowConnect) {
  if (WiFi.status() != WL_CONNECTED) return -1;
  int code = -1;
  for (int attempt = 0; attempt < 2; attempt++) {
    const bool reused = dbClient.connected();
    if (!reused && (!allowConnect ||
                    (rtdbRetryAt && int32_t(millis() - rtdbRetryAt) < 0))) {
      return RTDB_DEFERRED;
    }
    if (!dbHttp.begin(dbClient, url)) return -2;
    dbHttp.setReuse(true);
    dbHttp.setTimeout(RTDB_HTTP_TIMEOUT_MS);
    dbHttp.setConnectTimeout(RTDB_CONNECT_TIMEOUT_MS);
    dbHttp.addHeader("Content-Type", "application/json");

    dbClient.allowConnect = allowConnect;
    if (method == "GET") code = dbHttp.GET();
    else                 code = dbHttp.sendRequest(method.c_str(), body);
    dbClient.allowConnect = false;

    if (code >= 200 && code < 300 && method == "PATCH") {
      int remaining=dbHttp.getSize();
      if(remaining<0){
        ResponseDrain discard;
        if(dbHttp.writeToStream(&discard)<0)dbClient.stop();
      }else if(remaining>0){
        uint8_t bytes[256];
        while(remaining>0){
          const size_t wanted=remaining>int(sizeof bytes)?sizeof bytes:size_t(remaining);
          const size_t read=dbHttp.getStream().readBytes(bytes,wanted);
          if(read!=wanted){dbClient.stop();break;}
          remaining-=read;
        }
      }
      if (resp) resp->clear();
    } else if (code > 0 && resp) {
      *resp = dbHttp.getString();
    }
    dbHttp.end();
    if (code > 0) {
      rtdbRetryAt = 0;
      return code;
    }

    char err[96] = {};
    int tls = dbClient.lastError(err, sizeof err);
    if (tls < 0) Serial.printf("[TLS] RTDB: %d %s\n", tls, err);
    dbClient.stop();                        // conexion inservible: cerrarla
    if (!reused) {
      rtdbRetryAt = millis() + (beamWriteActive.load()?100:RTDB_RETRY_MS);
      return code;
    }
    if (!allowConnect) return code;
    // El heartbeat puede abrir una conexion si la guardada dejo de responder.
  }
  return code;
}


// Authenticated request dispatch (lines 500-545)
// ================= FIREBASE: REST =================
// query: parametros extra ya codificados para URL (o cadena vacia). out: cuerpo de respuesta (o NULL).
int firebaseRequestRaw(const String& method, const String& path, const String& query,
                      const String& json, String* out, bool allowConnect = false) {
  for (int attempt = 0; attempt < 2; attempt++) {
    if (!allowConnect && !dbClient.connected()) return RTDB_DEFERRED;
    if (!ensureToken(attempt == 1)) {
      Serial.println("[FB] sin token valido, no se envia " + method + " " + path);
      return -4;
    }
    String url = String(FIREBASE_DB_URL) + (path == "/" ? "/.json" : path + ".json") + "?auth=" + idToken;
    if (query.length()) url += "&" + query;

    String resp;
    int code = dbCall(method, url, json, &resp, allowConnect);
    if (code == RTDB_DEFERRED) return code;
    lastFbCode = code;
    // Los GET exitosos de /commands no se imprimen para no inundar el Serial
    if (!(method == "GET" && code == 200)) Serial.println("[FB] " + method + " " + path + " -> " + String(code));

    // 401 por token vencido: renovar y reintentar UNA vez (no si es "Permission denied")
    if (code == 401 && attempt == 0 && resp.indexOf("Permission denied") < 0) {
      logErrorBody(resp);
      Serial.println("   token rechazado, renovando y reintentando una vez");
      continue;
    }
    if (code < 0)         Serial.println("   " + HTTPClient::errorToString(code));
    else if (code >= 400) logErrorBody(resp);
    if (out) *out = std::move(resp);
    return code;
  }
  return -5;
}

void serviceBaseHeartbeat(bool allowConnect = false);

int firebaseRequestEx(const String& method, const String& path, const String& query,
                      const String& json, String* out) {
  // One TLS client, shared by the task. Check priority between network requests.
  serviceBaseHeartbeat();
  return firebaseRequestRaw(method, path, query, json, out);
}

int firebaseRequest(const String& method, const String& path, const String& json) {
  return firebaseRequestEx(method, path, "", json, nullptr);
}

// Cloud command polling, validation, and acknowledgment (lines 588-774)
void pollCommands() {
  // Ordenar por clave no necesita .indexOn; los push-id son cronologicos,
  // asi que limitToLast trae los comandos mas recientes y la respuesta queda acotada.
  String query = "orderBy=%22status%22&equalTo=%22pending%22&limitToFirst=32";
  String resp;
  int code = firebaseRequestEx("GET", "/commands", query, "", &resp);
  if (code == 400) {
    Serial.println("[CMD] Consulta por status rechazada; revisar indice, sin cambiar reglas.");
    code = firebaseRequestEx("GET", "/commands", "orderBy=%22%24key%22&limitToLast=32", "", &resp);
  }
  if (code != 200) return;

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, resp);
  if (err) { Serial.println(String("[CMD] respuesta de /commands ilegible: ") + err.c_str()); return; }
  resp = String();
  if (doc.isNull() || !doc.is<JsonObject>()) { firstPoll = false; return; }   // sin comandos

  bool clockOk = time(nullptr) > 1700000000;
  long long nowMs = (long long)time(nullptr) * 1000LL;

  // The RTDB object is unordered. Observe the newest valid desired state first.
  if (clockOk) {
    const int64_t now = receptionEpoch();
    for (JsonPair kv : doc.as<JsonObject>()) {
      JsonObjectConst c = kv.value().as<JsonObjectConst>();
      if (strcmp(c["status"]|"","pending") || strcmp(c["requestedBy"]|"","notification-engine")) continue;
      const int node=nodeIndexFor(c["device"]|"");
      if(node<0)continue;
      const char* action=c["action"]|"";
      if(!strcmp(action,"alert_pattern") && fmrV7Window(c,now,8000)){
        FmrPattern pattern;
        if(fmrParsePatternOrder(c,kv.key().c_str(),node+1,pattern) &&
           pattern.revision>latestPatternRevision[node].load())
          latestPatternRevision[node].store(pattern.revision);
      }else if((!strcmp(action,"beam_alert_enable") || !strcmp(action,"beam_alert_disable")) &&
               fmrV7Window(c,now,15000)){
        uint32_t revision;
        if(fmrBeamConfigOrder(c,kv.key().c_str(),node+1,revision) &&
           revision>latestBeamRevision[node].load())
          latestBeamRevision[node].store(revision);
      }
    }
  }

  for (JsonPair kv : doc.as<JsonObject>()) {
    if (!dbClient.connected()) break;
    const char* fbId = kv.key().c_str();
    if (strlen(fbId) == 0 || strlen(fbId) >= FBID_LEN) continue;
    if (!kv.value().is<JsonObject>()) continue;
    JsonObject c = kv.value().as<JsonObject>();
    const char* status = c["status"] | "";

    // Tras un reinicio: un 'acknowledged' pudo haberse enviado ya al nodo. NO se vuelve a ejecutar.
    if (firstPoll && strcmp(status, "acknowledged") == 0 && !wasSeen(fbId)) {
      rejectCmd(fbId, "quedo a medias antes del reinicio; no se re-ejecuta");
      continue;
    }
    if (strcmp(status, "pending") != 0) continue;
    if (wasSeen(fbId) || journalSeen(fbId)) continue;

    const char* device = c["device"] | "";
    const char* action = c["action"] | "";
    const char* reqBy  = c["requestedBy"] | "";
    int node = nodeIndexFor(device);
    const char* ble = node >= 0 ? fmrNodeActionFor(action) : baseActionFor(action);
    if (strcmp(device, "baseA") == 0) node = 3;
    if (strcmp(device, "baseB") == 0) node = 4;

    const bool isPattern=strcmp(action,"alert_pattern")==0;
    const bool isCalibration=strcmp(action,"mic_recalibrate")==0;
    const bool beamConfig=!strcmp(action,"beam_alert_enable")||!strcmp(action,"beam_alert_disable");
    const bool beamResolve=!strcmp(action,"beam_alert_resolve");
    const bool beamControl=beamConfig||beamResolve;
    if (node < 0) { rejectCmd(fbId, "device invalido"); continue; }
    if ((!ble && !isPattern && !beamControl) || ((isPattern||beamControl) && node>=3) || (isCalibration && node<3)){
      rejectCmd(fbId,"action invalida para destino");continue;
    }
    if ((isPattern||beamControl) ? strcmp(reqBy,"notification-engine")!=0 : !authorizedRequester(reqBy)){
      rejectCmd(fbId,"requestedBy no autorizado");continue;
    }
    FmrPattern pattern;
    if (isPattern && !fmrParsePatternOrder(c,fbId,node+1,pattern)){
      rejectCmd(fbId,"instantanea V7 invalida");continue;
    }
    if (isPattern) ble="P";
    FmrBeamToken beamToken;
    uint32_t beamRevision=0;
    if(beamConfig){
      if(!fmrBeamConfigOrder(c,fbId,node+1,beamRevision)){rejectCmd(fbId,"configuracion de haz invalida");continue;}
      ble=!strcmp(action,"beam_alert_enable")?"Q1":"Q0";
    }
    if(beamResolve){
      if(!fmrBeamResolveOrder(c,fbId,beamToken)){rejectCmd(fbId,"token de haz invalido");continue;}
      ble="Q2"; // Internal marker. The wire command is D3.
    }
    if (!c["createdAt"].is<long long>() && !c["createdAt"].is<double>()) { rejectCmd(fbId, "createdAt invalido"); continue; }

    nowMs = receptionEpoch();
    long long createdAt = c["createdAt"].as<long long>();
    uint32_t commandAt = millis() - (uint32_t)(nowMs > createdAt ? nowMs-createdAt : 0);
    if (clockOk) {
      const bool fresh=(isPattern||isCalibration||beamControl)?
        fmrV7Window(c,nowMs,isPattern?8000:isCalibration?45000:15000):
        fmrCommandFresh(createdAt,nowMs,millis());
      if (!fresh) { rejectCmd(fbId,"orden caducada");continue; }
    } else {
      // Nunca ejecutar sin reloj: no se puede comprobar vigencia.
      continue;
    }

    const bool laserOrder=fmrLaserAction(ble) && node>=0 && node<3;
    if (!laserOrder && !(node < 3 ? nodes_connected(node) : baseReady(node - 3))) {
      rejectCmd(fbId,"destino desconectado");continue;
    }
    if ((isPattern&&!nodeV2Ready(node)) || (isCalibration&&!baseCanCalibrate(node-3)) ||
        ((beamControl||pattern.id==8)&&!nodeBeamReady(node))){
      rejectCmd(fbId,"firmware incompatible");continue;
    }
    if (isPattern && pattern.revision<latestPatternRevision[node].load()){
      rejectCmd(fbId,"revision reemplazada");continue;
    }
    if(beamConfig && beamRevision<latestBeamRevision[node].load()){
      rejectCmd(fbId,"configuracion de haz reemplazada");continue;
    }
    if(!isPattern && node<3 && fmrManualOutputAction(ble)){
      if(!nodeManualReady(node)){rejectCmd(fbId,"firmware sin controles manuales V2");continue;}
      if(!ordinaryOutputAllowed(node,ble)){
        rejectCmd(fbId,(fmrManualNeedsQuiet(ble)&&notificationOwnsOutputs(node))?"prioridad de patron":"sin reporte efectivo vigente");
        continue;
      }
    }
    const uint32_t deadline=(isPattern||isCalibration||beamControl)?
      millis()+uint32_t(c["expiresAt"].as<int64_t>()-nowMs):commandAt+CMD_MAX_AGE_MS;

    // Keep manual commands ordered, including B00. It only silences a manual cycle.
    if (nodeBusy(node)) continue;

    int j = freeJobSlot();
    if (j < 0) continue;                             // sin lugar por ahora; sigue pending

    char allocated[9];
    if (isPattern && !patternRevisionNew(node,pattern.revision)){
      rejectCmd(fbId,"revision antigua");continue;
    }
    if(beamConfig && !beamRevisionNew(node,beamRevision)){
      rejectCmd(fbId,"revision de configuracion antigua");continue;
    }
    if (!journalClaim(fbId, laserOrder ? node|0x80 : node, allocated)) continue;
    if ((isPattern && !claimPatternRevision(node,pattern.revision)) ||
        (beamConfig && !claimBeamRevision(node,beamRevision))){
      rejectCmd(fbId,"NVS no disponible");continue;
    }
    // Primero avisar a Firebase. Si esto falla, NO se acciona el hardware.
    int pc = setCmdStatus(fbId, "acknowledged");
    if (pc != 200) {
      if (pc == 401) { Serial.println("[CMD] las reglas no permiten 'acknowledged'. Avisar a Ricardo."); markSeen(fbId); }
      continue;
    }
    markSeen(fbId);

    portENTER_CRITICAL(&jobMux);
    jobs[j].node = node;
    memcpy(jobs[j].act,ble,strlen(ble)+1);
    strncpy(jobs[j].fbId, fbId, FBID_LEN - 1);
    jobs[j].fbId[FBID_LEN - 1] = 0;
    memcpy(jobs[j].cmdId, allocated, 9);
    jobs[j].acceptedAt = commandAt;
    jobs[j].deadline = deadline;
    jobs[j].pattern = pattern;
    jobs[j].beamToken=beamToken;
    jobs[j].beamConfigRevision=beamRevision;
    jobs[j].calReportState = jobs[j].calPublished = 3;
    jobs[j].calEpoch = 0;
    jobs[j].calFinalAck = false;
    jobs[j].priorityRejected = false;
    jobs[j].patchTries = 0;
    jobs[j].state = JOB_QUEUED;
    portEXIT_CRITICAL(&jobMux);

    uint8_t idx = j;
    if (xQueueSend(jobQ, &idx, 0) != pdTRUE) finishJob(j, false);
    Serial.printf("[CMD] %s  %s %s -> N%d %s (acknowledged)\n", fbId, device, action, node + 1, ble);
  }
  firstPoll = false;
}


// Cloud command results (lines 775-818)
// Publica completed / failed de los trabajos que loop() ya resolvio
void reportJobs() {
  for (int j = 0; j < MAX_JOBS; j++) {
    uint8_t st;
    bool priorityRejected;
    char fbId[FBID_LEN], cmdId[9];
    portENTER_CRITICAL(&jobMux);
    st = jobs[j].state;
    priorityRejected=jobs[j].priorityRejected;
    // The engine needs mic/calibration before seeing completed.
    if (st==JOB_OK && !strcmp(jobs[j].act,"MC") && jobs[j].calPublished!=1) st=JOB_SENT;
    memcpy(fbId, jobs[j].fbId, FBID_LEN);
    memcpy(cmdId, jobs[j].cmdId, 9);
    portEXIT_CRITICAL(&jobMux);
    if (st != JOB_OK && st != JOB_FAIL) continue;
    const bool laser=fmrLaserAction(jobs[j].act);
    int code;
    if(laser){
      code=publishLaserTerminal(j);
      if(code==LASER_REPORT_DEFERRED)continue;
      st=jobs[j].state;
    }
    const char* status = (st == JOB_OK) ? "completed" : "failed";
    if(!laser || st==JOB_FAIL || code==200)journalResult(fbId, st == JOB_OK);
    if(!laser)code=st==JOB_FAIL&&priorityRejected?setManualPriorityFailure(fbId):setCmdStatus(fbId,status);
    if (code == RTDB_DEFERRED) continue;
    bool done = (code == 200);
    if (done) journalDone(fbId, st == JOB_OK);
    if (done) {
      Serial.printf("[CMD] %s (BLE %s) -> %s\n", fbId, cmdId[0] ? cmdId : "--------", status);
    } else {
      jobs[j].patchTries++;                          // solo esta tarea toca patchTries
      if (jobs[j].patchTries >= 5) {
        Serial.printf("[CMD] %s: no se pudo publicar '%s' (HTTP %d). Se abandona.\n", fbId, status, code);
        done = true; // diario NVS conserva el resultado para recuperarlo
      }
    }
    if (done) {
      portENTER_CRITICAL(&jobMux);
      jobs[j].state = JOB_FREE;
      portEXIT_CRITICAL(&jobMux);
    }
  }
}

// Wi-Fi reconnect service (lines 828-849)
void serviceWifi(){
  static uint32_t lastRssiAt=0,nextTry=millis()+6000,seenGeneration=wifiGeneration.load();
  static uint8_t tries=0;
  const uint32_t now=millis(), generation=wifiGeneration.load();
  if(wifiHasIp){
    tries=0;nextTry=now+6000;seenGeneration=generation;
    if(now-lastRssiAt>=2000){lastRssiAt=now;wifiRssi=WiFi.RSSI();}
  }else{
    if(generation!=seenGeneration){
      seenGeneration=generation;
      Serial.printf("[WiFi] fuera de linea asociados=%u motivo=%d caidas=%lu\n",
        unsigned(wifiAssociated.load()),wifiReason.load(),(unsigned long)wifiDrops.load());
      nextTry=now+(1000u<<tries);
    }
    if(int32_t(now-nextTry)>=0){
      ++wifiRetries;
      if(tries<4)++tries;
      nextTry=now+(1000u<<tries);
      WiFi.reconnect();
    }
  }
}

// Wi-Fi setup with external configuration (lines 1053-1082)
// ================= WIFI WPA2-ENTERPRISE (sin bloquear) =================
void startWiFi() {
  WiFi.onEvent([](arduino_event_id_t event,arduino_event_info_t info){
    if(event==ARDUINO_EVENT_WIFI_STA_CONNECTED)wifiAssociated=true;
    else if(event==ARDUINO_EVENT_WIFI_STA_GOT_IP){wifiHasIp=true;++wifiGeneration;}
    else if(event==ARDUINO_EVENT_WIFI_STA_DISCONNECTED){
      wifiReason=info.wifi_sta_disconnected.reason;
      wifiAssociated=false;wifiHasIp=false;++wifiDrops;++wifiGeneration;
    }else if(event==ARDUINO_EVENT_WIFI_STA_LOST_IP){
      wifiHasIp=false;++wifiGeneration;
    }
  });
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);

#if ESP_ARDUINO_VERSION_MAJOR >= 3
  esp_eap_client_set_identity((uint8_t*)WIFI_USER, strlen(WIFI_USER));
  esp_eap_client_set_username((uint8_t*)WIFI_USER, strlen(WIFI_USER));
  esp_eap_client_set_password((uint8_t*)WIFI_PASS, strlen(WIFI_PASS));
  esp_wifi_sta_enterprise_enable();
#else
  esp_wifi_sta_wpa2_ent_set_identity((uint8_t*)WIFI_USER, strlen(WIFI_USER));
  esp_wifi_sta_wpa2_ent_set_username((uint8_t*)WIFI_USER, strlen(WIFI_USER));
  esp_wifi_sta_wpa2_ent_set_password((uint8_t*)WIFI_PASS, strlen(WIFI_PASS));
  esp_wifi_sta_wpa2_ent_enable();
#endif

  WiFi.begin(WIFI_SSID);
  Serial.println("[WiFi] conectando al Tec en segundo plano...");
}

// Queued BLE command and GATT write handling (lines 1154-1295)
int fmrGattDone(uint16_t,const ble_gatt_error* error,ble_gatt_attr*,void*){
  if(error && error->status && error->status!=BLE_HS_EDONE)++gattErrors;
  return 0;
}

bool writeNodeAsync(int node,const uint8_t* data,size_t len){
  auto& n=nodes[node];
  auto* rx=n.rx;
  if(!n.connected || !rx)return false;
  const int rc=ble_gattc_write_flat(n.client->getConnHandle(),rx->getHandle(),data,len,fmrGattDone,nullptr);
  if(rc)++gattErrors;
  return rc==0;
}

void pushMsg(uint8_t node,uint32_t session,const uint8_t* data,size_t len) {
  Msg m{};
  m.node=node;m.session=session;m.arrived=millis();m.seq=++inboundSequence;
  size_t copy = len < sizeof(m.d) - 1 ? len : sizeof(m.d) - 1;
  m.len = len > 255 ? 255 : len;
  memcpy(m.d, data, copy);
  m.d[copy] = 0;
  if(m.len>=5 && m.len<=8 && m.d[0]=='V'){
    portENTER_CRITICAL(&helloMux);
    hello[node]=m;helloPending[node]=true;
    portEXIT_CRITICAL(&helloMux);
  }else if(xQueueSend(msgQ,&m,0)!=pdTRUE)++nodeQueueDrops;
}

struct Pending {
  bool used;
  uint8_t node;
  char id[9];
  char act[FMR_NODE_ACTION_SIZE];
  unsigned long sentAt;
  uint8_t tries;
  int8_t job;             // indice en jobs[] si vino de Firebase; -1 si vino del Serial
};
Pending pend[8];
// Los IDs ahora proceden del bloque persistente reservado en NVS.

bool writeCmd(int idx) {
  Pending& p = pend[idx];
  Node& n = nodes[p.node];
  if (!n.connected || !n.rx) return false;
  if (p.job>=0 && jobs[p.job].pattern.revision) {
    const auto& job=jobs[p.job];
    uint8_t out[FMR_PATTERN_V2_BYTES];
    const uint32_t now=millis();
    if (!nodeV2Ready(p.node) || int32_t(now-job.deadline)>=0 ||
        job.pattern.revision!=latestPatternRevision[p.node].load() ||
        (job.pattern.id==8&&!nodeBeamReady(p.node)) ||
        !fmrEncodePattern(job.pattern,strtoul(p.id,nullptr,16),now-job.acceptedAt,out)) {
      finishJob(p.job,false);
      p.used=false;
      return false;
    }
    p.sentAt=now;
    ++p.tries;
    Serial.printf("[N%d] TX P%02u id=%s rev=%lu intento=%u\n",p.node+1,job.pattern.id,
      p.id,(unsigned long)job.pattern.revision,p.tries);
    return writeNodeAsync(p.node,out,sizeof out);
  }
  if(p.job>=0 && p.act[0]=='Q'){
    const auto& job=jobs[p.job];
    const uint32_t now=millis();
    if(!nodeBeamReady(p.node) || int32_t(now-job.deadline)>=0 ||
       (job.beamConfigRevision && job.beamConfigRevision!=latestBeamRevision[p.node].load())){
      finishJob(p.job,false);p.used=false;return false;
    }
    if(job.beamToken.boot){
      uint8_t out[13];
      fmrEncodeBeamResolve(strtoul(p.id,nullptr,16),job.beamToken,out);
      p.sentAt=now;++p.tries;
      Serial.printf("[N%d] TX D3 id=%s intento=%u\n",p.node+1,p.id,p.tries);
      return writeNodeAsync(p.node,out,sizeof out);
    }
  }
  if(fmrManualOutputAction(p.act) &&
     (!nodeManualReady(p.node) || !ordinaryOutputAllowed(p.node,p.act) ||
      (p.job>=0 && int32_t(millis()-jobs[p.job].deadline)>=0))){
    Serial.printf("[N%d] %s descartado: capacidad, prioridad o vencimiento\n",p.node+1,p.act);
    if(p.job>=0)finishJobByAck(p.job,false,fmrManualNeedsQuiet(p.act)&&notificationOwnsOutputs(p.node));
    p.used=false;
    return false;
  }
  char buf[20];
  int len = snprintf(buf, sizeof(buf), "C,%s,%s", p.id, p.act);
  bool ok = writeNodeAsync(p.node,(const uint8_t*)buf,len);
  p.sentAt = millis();
  p.tries++;
  Serial.printf("[N%d] TX %s (intento %d) %s\n", p.node + 1, buf, p.tries, ok ? "" : "ERROR de escritura");
  return ok;
}

// job = -1 para comandos del Serial. Devuelve true si el comando quedo registrado y en curso.
bool sendCommand(int node, const char* act, int job) {
  if (node < 0 || node >= NUM_NODES) { Serial.println("Nodo invalido (1-3)"); return false; }
  const bool isPattern=job>=0 && jobs[job].pattern.revision;
  if (fmrLaserAction(act)) return false; // Laser GPIO goes through the coordinator.
  if (!isPattern && !(job>=0 && act[0]=='Q') && !fmrValidNodeAction(act)) { Serial.println("Accion invalida"); return false; }
  if (!nodes[node].connected)        { Serial.printf("[N%d] no conectado\n", node + 1); return false; }

  if(!isPattern && fmrManualOutputAction(act) &&
     (!nodeManualReady(node) || !ordinaryOutputAllowed(node,act))){
    Serial.printf("[N%d] %s rechazado: capacidad, prioridad o estado efectivo\n",node+1,act);
    if(job>=0)finishJobByAck(job,false,fmrManualNeedsQuiet(act)&&notificationOwnsOutputs(node));
    return false;
  }
  for (int k = 0; k < 8; k++) {
    Pending& p = pend[k];
    if (!p.used) {
      p.used = true;
      p.node = node;
      p.tries = 0;
      p.job = job;
      if (job >= 0) memcpy(p.id, jobs[job].cmdId, 9);
      else if (!allocateManualId(p.id)) { p.used = false; return false; }
      memcpy(p.act,act,strlen(act)+1);
      if (job >= 0) {
        portENTER_CRITICAL(&jobMux);
        memcpy(jobs[job].cmdId, p.id, 9);            // relacion firebaseId <-> cmdId
        jobs[job].state = JOB_SENT;
        portEXIT_CRITICAL(&jobMux);
        Serial.printf("[CMD] %s <-> BLE %s\n", jobs[job].fbId, p.id);
      }
      writeCmd(k);
      return true;
    }
  }
  Serial.println("Demasiados comandos pendientes");
  return false;
}

void failPendingOf(int node, const char* why) {
  for (auto& p : pend) {
    if (p.used && p.node == node) {
      Serial.printf("[N%d] comando %s FALLO (%s)\n", node + 1, p.id, why);
      if (p.job >= 0) finishJob(p.job, false);       // -> Firebase: failed
      p.used = false;
    }
  }
}

// BLE callbacks (lines 1433-1465)
class ClientCb : public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient* c, int reason) override {
    for (int i = 0; i < NUM_NODES; i++) {
      if (nodes[i].client == c) {
        nodes[i].connected=false;
        nodes[i].dropReason=reason;
        nodes[i].dropped=true;
      }
    }
  }
};
ClientCb clientCb;

class ScanCb : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* d) override {
    discoverBaseB(d);
    std::string name = d->getName();
    if (name.size() != 6 || name.compare(0, 5, "FMR-N") != 0) return;
    int k = name[5] - '1';
    if (k < 0 || k >= NUM_NODES) return;
    if (!d->isAdvertisingService(serviceUUID)) return;

    Node& n = nodes[k];
    portENTER_CRITICAL(&advertiseMux);
    if (!n.connected && !n.found && !n.pending && int32_t(millis()-n.retryAt.load())>=0) {
      n.address=d->getAddress();
      n.found=true;
    }
    portEXIT_CRITICAL(&advertiseMux);
  }
  void onScanEnd(const NimBLEScanResults& results, int reason) override {}
};
ScanCb scanCb;

// Central BLE setup (lines 1553-1582)
// ================= SETUP / LOOP =================
void startBle() {
  if(!NimBLEDevice::init("FMR-BaseA")){
    Serial.printf("[BLE] inicio fallo heap=%lu maxBlock=%lu\n",ESP.getFreeHeap(),ESP.getMaxAllocHeap());
    return;
  }
  NimBLEDevice::setMTU(23);
  NimBLEDevice::setPower(9);
  if (!bClient) setupBaseB();

  for (int i = 0; i < NUM_NODES; i++) {
    if (!nodes[i].client) nodes[i].client = NimBLEDevice::createClient();
    if (!nodes[i].client) continue;
    nodes[i].client->setClientCallbacks(&clientCb, false);
    nodes[i].client->setConnectionParams(24, 40, 0, 400);
    nodes[i].client->setConnectTimeout(5000);
  }

  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&scanCb, false);
  scan->setMaxResults(0);  // Los callbacks copian los anuncios que usa FMR.
  scan->setActiveScan(true);
  scan->setInterval(160);                        // escaneo por ciclos: deja radio libre para WiFi
  scan->setWindow(30);
  const bool clientsReady=nodes[0].client && nodes[1].client && nodes[2].client &&
    (!FMR_ENABLE_BASE_B || bClient);
  bleRunning.store(clientsReady);
  if(!clientsReady)return;
  Serial.printf("[BLE] iniciado. heap=%lu maxBlock=%lu\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}
