// Source excerpts from FMR_Nodo_V2.ino (Full V7).
// Original blocks are listed by source line. This file is for reading.

// Original source header (lines 1-26)
/*
  FMR - NODO (ESP32-C3 SuperMini)  |  V7 final R4  |  BLE 2.1 (capacidad 1F)
  Periferico BLE (servidor GATT) con NimBLE-Arduino 2.x
  UN solo firmware para los 3 nodos: cambiar unicamente NODE_ID (1, 2 o 3).
  Pinout: LDR GPIO0 | Laser GPIO4 | RGB GPIO5/6/7 | Buzzer pasivo GPIO10

  Base: "nodos tentativo final" (V7 fase 1). Se conservan pinout, filtro LDR, umbrales,
  histeresis, antirrebote de 200 ms, PWM y el arbitro de dos capas.

  Contrato implementado (FMR_Protocolo_BLE_V2_Nodos_Mike + FMR_V7_Protocolo_BLE_JSON_Haz_V2_1 +
  FMR_Cambios_Nodos_Mike_BLE_2_1):
  - Negociacion: tras suscribirse se envia V,<id>,2,1F y luego S, O, P/D5, D7 y los D2 retenidos.
  - BLE 2.1: cada nodo es RECEPTOR de un laser ajeno (receiverOf {1:2,2:3,3:1}); su LDR depende de la
    fuente (sourceOf {1:3,2:1,3:2}), NO de su propio laser. Base A coordina con D6 (A->nodo, 11 B) y el
    nodo informa su estado con D7 (14 B). L0/L1 solo manejan el GPIO del laser propio.
  - C,<cmdId>,L0/L1 | R0..R8 | B00..B08 | Q0/Q1 (ASCII); A,<cmdId>,<0|1>[,P].
  - D1 (19 B, patron remoto P00..P08), D2 (15 B), D3 (13 B), D4 (10 B), D5 (14 B), little-endian.
  - 20 controles individuales; R/B00 siempre ACK 1; B01..B08 un solo ciclo, ACK 0,P bajo alerta.
  - 8 patrones con RGB/sonido del catalogo; prioridad P06>P03>P08>P02>P05>P07>P04>P01>manual.
  - P08 autonomo con token (bootId, beamSeq), cola de eventos D2 (32) hasta D4.
  - D6 SOURCE_OFF (fuente apagada de forma intencional) con P08 local activa: cierra solo ese token y
    encola D2 fase 4 (antes del ACK). L0/L1 ya NO tocan el detector, el incidente ni Q.
  - Cache de ACK (16 entradas) por cmdId: mismo ID/mismo payload reenvia el ACK original.

  Decisiones propias documentadas en FMR_Nodos_V2_Informe.md (politicas pendientes con Ricardo).
*/

// Pattern catalog and output arbitration (lines 199-410)
// ================= CATALOGO =================
// Codigo fisico R del LED por patron: P01->R3 azul, P02->R6, P03->R1, P04->R2, P05->R4, P06->R5, P07->R7, P08->R8
const uint8_t P2R[9] = {0, 3, 6, 1, 2, 4, 5, 7, 8};

#if FMR_COLORS_CONTRACT
const uint8_t MCOL[9][3] = {          // indice = R fisico
  {0, 0, 0},
  {239, 68, 68},                      // R1 rojo     #EF4444 (P03)
  {34, 197, 94},                      // R2 verde    #22C55E (P04)
  {37, 99, 235},                      // R3 azul     #2563EB (P01)
  {234, 179, 8},                      // R4 amarillo #EAB308 (P05)
  {139, 92, 246},                     // R5 morado   #8B5CF6 (P06)
  {249, 115, 22},                     // R6 naranja  #F97316 (P02)
  {6, 182, 212},                      // R7 cian     #06B6D4 (P07)
  {232, 244, 255}                     // R8 blanco frio #E8F4FF (P08)
};
#else
const uint8_t MCOL[9][3] = {
  {0, 0, 0}, {255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0},
  {255, 0, 150}, {255, 120, 0}, {0, 255, 255}, {255, 255, 255}
};
#endif

// Secuencias de buzzer (Hz : ms; 0 = silencio). Totales: 400, 3000, 1180, 800, 2000, 3400, 1500, 1200
const Step SQ1[] = {{1000,150},{0,100},{1300,150}};
const Step SQ2[] = {{1200,500},{0,250},{900,500},{0,250},{700,1500}};
const Step SQ3[] = {{1800,180},{0,120},{1800,180},{0,120},{1800,180},{0,400}};
const Step SQ4[] = {{800,200},{0,100},{1200,200},{0,100},{1600,200}};
const Step SQ5[] = {{1500,400},{0,300},{1500,400},{0,300},{1500,600}};
const Step SQ6[] = {{600,800},{0,200},{600,800},{0,200},{1300,800},{0,600}};
const Step SQ7[] = {{1600,250},{0,100},{1200,250},{0,100},{800,300},{0,100},{1100,400}};
const Step SQ8[] = {{2100,180},{0,160},{1700,180},{0,160},{2100,180},{0,160},{1700,180}};
const Step* const SEQ[9]  = {nullptr, SQ1, SQ2, SQ3, SQ4, SQ5, SQ6, SQ7, SQ8};
const uint8_t     SEQN[9] = {0, 3, 5, 6, 5, 5, 6, 7, 7};
const uint16_t    SEQ_TOTAL[9] = {0, 400, 3000, 1180, 800, 2000, 3400, 1500, 1200};

// Frecuencia en el instante t de la secuencia id. alive=false si t ya paso el final.
int seqFreq(uint8_t id, uint32_t t, bool* alive) {
  *alive = false;
  if (id < 1 || id > 8 || t >= SEQ_TOTAL[id]) return 0;
  *alive = true;
  uint32_t acc = 0;
  for (uint8_t i = 0; i < SEQN[id]; i++) {
    acc += SEQ[id][i].ms;
    if (t < acc) return SEQ[id][i].f;
  }
  return 0;
}

// LED: intensidad 0..255 en el instante t (ms desde el inicio de la capa)
int ledLevel(uint8_t id, uint32_t t) {
  switch (id) {
    case 1: return 255;                                   // fijo (vence por ledEnd, 5 s)
    case 2: return (t % 800) < 400 ? 255 : 0;             // 400 ON / 400 OFF
    case 3: return (t % 300) < 150 ? 255 : 0;             // 150 / 150
    case 4: return 255;                                   // fijo (5 s)
    case 5: {                                             // 1000 sube + 1000 baja
      uint32_t p = t % 2000;
      return p < 1000 ? (int)(p * 255 / 1000) : (int)((2000 - p) * 255 / 1000);
    }
    case 6: return (t % 1200) < 800 ? 255 : 0;            // 800 ON / 400 OFF
    case 7: return 255;                                   // fijo hasta resolver
    case 8: {                                             // 150 ON /150 OFF /150 ON /750 OFF
      uint32_t p = t % 1200;
      return (p < 150 || (p >= 300 && p < 450)) ? 255 : 0;
    }
  }
  return 0;
}

// ================= RGB =================
uint8_t GAMMA_LUT[256];
void gammaInit() {
  for (int i = 0; i < 256; i++) GAMMA_LUT[i] = (uint8_t)(255.0f * powf(i / 255.0f, LED_GAMMA) + 0.5f);
}

void rgbSet(uint8_t r, uint8_t g, uint8_t b) {
  static int16_t lr = -1, lg = -1, lb = -1;
  if (r == lr && g == lg && b == lb) return;
  lr = r; lg = g; lb = b;
  pwmDuty(PIN_R, CH_R, (uint32_t)GAMMA_LUT[r] * LED_GAIN_R / 255 * LED_BRIGHT / 255);
  pwmDuty(PIN_G, CH_G, (uint32_t)GAMMA_LUT[g] * LED_GAIN_G / 255 * LED_BRIGHT / 255);
  pwmDuty(PIN_B, CH_B, (uint32_t)GAMMA_LUT[b] * LED_GAIN_B / 255 * LED_BRIGHT / 255);
}

void setLaser(bool on) {
  digitalWrite(PIN_LASER, on ? HIGH : LOW);
  stLaser = on ? 1 : 0;
  stateDirty = true;
}

// ================= CAPAS DE PATRON: 0 = remoto (D1), 1 = P08 local (incidente de haz) =================
#define SL_REMOTE 0
#define SL_LOCAL  1
Slot slots[2];
uint32_t incSeq = 0;                  // beamSeq del incidente local activo
uint32_t incBoot = 0;                 // bootId del incidente local activo (puede ser de un arranque anterior si se restauro)
uint32_t lastResolvedSeq = 0;         // ultimo beamSeq resuelto por D3 (idempotencia)
uint32_t lastResolvedBoot = 0;
bool supDis = false;                  // bloqueo ocurrido con P08 deshabilitado
bool supD3 = false;                   // incidente resuelto por D3: suprimido hasta clear confirmado

bool ledAlive(const Slot& s, uint32_t now)   { return s.active && (s.ledPersist || !reached(now, s.ledEnd)); }
bool soundAlive(const Slot& s, uint32_t now) { return s.active && (s.snd == 2 || (s.snd == 1 && !reached(now, s.sndEnd))); }

int slotFreq(const Slot& s, uint32_t now, bool* alive) {
  *alive = false;
  if (!soundAlive(s, now)) return 0;
  uint32_t t;
  if (s.snd == 2) t = (now - s.startAt) % SEQ_TOTAL[s.id];
  else            t = s.sndOff + (now - s.startAt);
  return seqFreq(s.id, t, alive);
}

// Ganador por prioridad (PRIO: 1 = maxima). forLed: capas con LED vivo. Si no: capas vivas (LED o sonido),
// asi un LED ganador cuyo sonido ya termino mantiene silencio y no cede el buzzer a una prioridad menor.
// Empate P08 remoto contra P08 local: gana el local.
const uint8_t PRIO[9] = {9, 8, 4, 2, 7, 5, 1, 6, 3};
int pickWinner(bool forLed, uint32_t now) {
  int best = -1;
  for (int i = 0; i < 2; i++) {
    const Slot& s = slots[i];
    if (!s.active) continue;
    bool la = ledAlive(s, now);
    bool ok = forLed ? la : (la || soundAlive(s, now));
    if (!ok) continue;
    if (best < 0 || PRIO[s.id] < PRIO[slots[best].id] ||
        (PRIO[s.id] == PRIO[slots[best].id] && i == SL_LOCAL)) best = i;
  }
  return best;
}
bool patternBusy(uint32_t now) { return pickWinner(false, now) >= 0; }   // hay alerta dominando

// ================= BUZZER (tono) y MANUAL B01..B08 (un ciclo) =================
int curFreq = -1;
void setTone(int f) {
  if (f == curFreq) return;
  curFreq = f;
  buzzerTone(f);
}

void manualBuzzerStop() {
  if (manBz) { manBz = 0; stateDirty = true; }
}

// ================= SALIDAS: aplica el ganador y calcula lo que se reporta (O, P, D5) =================
uint8_t effLed = 0, effBz = 0, effOrigin = 0;    // O: codigo R fisico, codigo B, origen 0/1/2
uint8_t effPattern = 0;                          // patron efectivo de notificacion (D5)
bool effLedAct = false, effSndAct = false;
uint8_t remLed = 0, remSnd = 0;                  // componentes logicos del patron remoto (P)

void consumeFinite(Slot& s, int idx, uint32_t now) {  // el sonido finito vencio: consumido, nunca se repite
  if (s.active && s.snd == 1 && reached(now, s.sndEnd)) {
    s.snd = 0;
    if (idx == SL_REMOTE && s.token != 0 && s.token != csTok) {
      csTok = s.token;
      prefs.begin("fmr", false); prefs.putUInt("cs", csTok); prefs.end();
    }
  }
}

void outputsService() {
  uint32_t now = nowMs();

  for (int i = 0; i < 2; i++) consumeFinite(slots[i], i, now);

  Slot& rs = slots[SL_REMOTE];
  if (rs.active && !ledAlive(rs, now) && !soundAlive(rs, now)) rs.active = false;   // remoto finito vencido

  int wl = pickWinner(true, now);
  int wb = pickWinner(false, now);

  // ---- LED ----
  if (wl >= 0) {
    const Slot& s = slots[wl];
    int lv = ledLevel(s.id, now - s.startAt);
    const uint8_t* c = MCOL[P2R[s.id]];
    rgbSet((uint16_t)c[0] * lv / 255, (uint16_t)c[1] * lv / 255, (uint16_t)c[2] * lv / 255);
    effLed = P2R[s.id];
  } else {
    rgbSet(MCOL[manLed][0], MCOL[manLed][1], MCOL[manLed][2]);
    effLed = manLed;
  }

  // ---- Buzzer ----
  effSndAct = false;
  if (wb >= 0) {
    manualBuzzerStop();                         // una alerta cancela el sonido manual; no se reanuda
    const Slot& s = slots[wb];
    bool alive;
    int f = slotFreq(s, now, &alive);
    setTone(alive ? f : 0);
    effSndAct = soundAlive(s, now);
    effBz = effSndAct ? s.id : 0;
    effOrigin = (wb == SL_LOCAL) ? 2 : 1;
    effPattern = s.id;
  } else {
    effOrigin = 0;
    effPattern = 0;
    if (manBz) {
      bool alive;
      int f = seqFreq(manBz, now - manBzStart, &alive);
      if (!alive) { manBz = 0; stateDirty = true; setTone(0); effBz = 0; }
      else { setTone(f); effBz = manBz; }
    } else {
      setTone(0);
      effBz = 0;
    }
  }
  effLedAct = (wl >= 0);
  if (wb < 0 && wl >= 0) { effOrigin = (wl == SL_LOCAL) ? 2 : 1; effPattern = slots[wl].id; }


// Beam filtering state and autonomous incident lifecycle (lines 550-663)
void ldrReset() { ldrFilt = -1; candBeam = 2; candSince = 0; invSince = 0; }

void openIncident(bool observed) {
  Slot& s = slots[SL_LOCAL];
  if (s.active) return;
  beamSeq++;
  if (beamSeq == 0) beamSeq = 1;
  incSeq = beamSeq; incBoot = bootId;
  s.active = true; s.id = 8; s.token = 0;
  s.startAt = nowMs();
  s.ledPersist = true; s.ledEnd = 0;
  s.snd = 1; s.sndOff = 0; s.sndEnd = s.startAt + SEQ_TOTAL[8];   // sonido una sola vez
  evEnqueue(incBoot, incSeq, 1);                // tambien guarda el incidente activo (token) en NVS
  Serial.printf("[HAZ] incidente boot=%08lX seq=%lu abierto%s\n", (unsigned long)incBoot, (unsigned long)incSeq,
                observed ? "" : " (el instante del corte no se observo)");
}

void closeIncidentClear() {
  Slot& s = slots[SL_LOCAL];
  if (!s.active) return;
  s.active = false;
  evEnqueue(incBoot, incSeq, 0);
  Serial.printf("[HAZ] incidente seq=%lu cerrado (haz restaurado)\n", (unsigned long)incSeq);
}

void onBeamChange(uint8_t from, uint8_t to, bool invalid) {
  if (to == 1) {
    if (!slots[SL_LOCAL].active) {
      if (p08Enabled && !supD3 && !supDis) openIncident(from == 0);
      else if (!p08Enabled) supDis = true;
    }
  } else if (to == 0) {
    bool wasActive = slots[SL_LOCAL].active, hadSup = supD3;
    supDis = false; supD3 = false;              // un clear confirmado rearma
    closeIncidentClear();
    if (!wasActive && hadSup) persistAll();     // ya no hay supresion que recordar tras un reinicio
  } else if (invalid && slots[SL_LOCAL].active) {
    evEnqueue(incBoot, incSeq, 3);              // perdida de lectura durante el incidente: no cierra
  }
}

void setBeam(uint8_t nb, bool invalid) {
  uint8_t old = stBeam;
  if (nb == old) return;
  stBeam = nb;
  stateDirty = true;
  Serial.printf("[HAZ] beam %u -> %u (filtrado=%.0f)\n", old, nb, ldrFilt);
  onBeamChange(old, nb, invalid);
}

// Mide siempre (filtro 0.2, 10 ms). Solo EVALUA transiciones cuando Base A dejo el enlace armado (D6 mode 3):
//   UNKNOWN / INHIBITED / SOURCE_OFF  -> se muestrea pero no hay transiciones opticas ni incidentes.
//   STABILIZING                       -> beam=2 hasta confirmar libre/bloqueado con el antirrebote de 200 ms.
//   AVAILABLE                         -> logica original: histeresis + antirrebote de 200 ms.
// El detector NO depende de stLaser (el LDR recibe el laser de OTRO nodo).
void updateBeam() {
  unsigned long now = millis();
  if (now - lastSample < 10) return;
  lastSample = now;
  uint32_t t = (uint32_t)now;

  int raw = analogRead(PIN_LDR);
  float v = LDR_BRIGHT_IS_HIGH ? raw : (4095 - raw);
  if (ldrFilt < 0) ldrFilt = v; else ldrFilt += (v - ldrFilt) * 0.2f;

#if LDR_DEBUG
  if (now - lastDbg >= 500) {
    lastDbg = now;
    Serial.printf("[LDR] raw=%d filtrado=%.0f enlace=%d beam=%d\n", raw, ldrFilt, lkState, stBeam);
  }
#endif

  if (lkState == LK_INHIBITED || lkState == LK_SOURCE_OFF || (lkState == LK_UNKNOWN && lkMode != 3)) {
    candBeam = 2; candSince = 0; invSince = 0;     // sin evaluar; al entrar a estabilizacion se reinicia el candidato
    return;
  }

  bool invalid = false;
#if FMR_LDR_INVALID_ON_ZERO
  if (raw <= 0) { if (!invSince) invSince = t ? t : 1; invalid = (uint32_t)(t - invSince) >= LDR_DEBOUNCE_MS; }
  else invSince = 0;
#endif

  if (lkState == LK_UNKNOWN) {                     // mode 3 pero lectura perdida: al volver se re-estabiliza
    if (!invalid && !invSince) { ldrReset(); lkState = LK_STABILIZING; }
    return;
  }

  uint8_t tgt = 2;                                 // lectura clasificada: 0 libre, 1 bloqueado, 2 banda de histeresis
  if (ldrFilt >= LDR_CLEAR_ABOVE) tgt = 0;
  else if (ldrFilt <= LDR_BLOCKED_BELOW) tgt = 1;

  if (lkState == LK_STABILIZING) {
    if (invalid) { lkState = LK_UNKNOWN; candBeam = 2; return; }
    if (invSince || tgt == 2) { candBeam = 2; return; }
    if (candBeam != tgt) { candBeam = tgt; candSince = t; }
    else if ((uint32_t)(t - candSince) >= LDR_DEBOUNCE_MS) {
      lkState = LK_AVAILABLE;                      // solo ahora se publica beam 0/1 confirmado
      setBeam(tgt, false);
    }
    return;
  }

  // LK_AVAILABLE
  if (invalid) {                                   // lectura perdida de verdad: beam=2 (+ fase 3 si hay incidente)
    lkState = LK_UNKNOWN; candBeam = 2;
    setBeam(2, true);
    return;
  }
  uint8_t target = invSince ? stBeam : (tgt == 2 ? stBeam : tgt);
  if (target == stBeam) { candBeam = stBeam; return; }
  if (candBeam != target) { candBeam = target; candSince = t; }
  else if ((uint32_t)(t - candSince) >= LDR_DEBOUNCE_MS) setBeam(target, false);
}

// BLE link, queueing, and reporting (lines 665-830)
// ================= BLE: salida con cola y separacion =================
NimBLEServer* bleServer = nullptr;
NimBLECharacteristic* txChar = nullptr;
NimBLECharacteristic* rxChar = nullptr;

volatile bool bleConnected = false;
volatile bool bleSubscribed = false;
volatile bool helloPending = false;
volatile bool txResetReq = false;
unsigned long lastAdvCheck = 0;
uint32_t lastTx = 0, lastReport = 0;
QueueHandle_t rxQ;

TxItem txq[TXQ_N];
uint8_t txHead = 0, txCount = 0;

uint8_t txFree() { return TXQ_N - txCount; }
bool txPush(const uint8_t* d, uint8_t len) {
  if (len > 20 || txCount >= TXQ_N) return false;
  TxItem& it = txq[(txHead + txCount) % TXQ_N];
  it.len = len; memcpy(it.d, d, len);
  txCount++;
  return true;
}
bool txText(const char* s) { return txPush((const uint8_t*)s, (uint8_t)strlen(s)); }
bool txFront(const char* s) {                       // los ACK salen antes que el resto de lo encolado
  uint8_t len = (uint8_t)strlen(s);
  if (len > 20 || txCount >= TXQ_N) return false;
  txHead = (txHead + TXQ_N - 1) % TXQ_N;
  txq[txHead].len = len; memcpy(txq[txHead].d, s, len);
  txCount++;
  return true;
}

void txPump() {
  if (txResetReq) { txCount = 0; txResetReq = false; }
  if (!bleConnected || !bleSubscribed || txCount == 0) return;
  uint32_t now = nowMs();
  if ((uint32_t)(now - lastTx) < TX_GAP_MS) return;
  TxItem& it = txq[txHead];
  txChar->setValue(it.d, it.len);
  txChar->notify();
  txHead = (txHead + 1) % TXQ_N;
  txCount--;
  lastTx = now;
}

// ---- Reportes ----
uint8_t lastO[3], lastP[3], lastD5[14], lastD7[14];
uint32_t lastD7At = 0;

void buildO(uint8_t* o)  { o[0] = effLed; o[1] = effBz; o[2] = effOrigin; }
void buildP(uint8_t* p) {
  p[0] = slots[SL_REMOTE].active ? slots[SL_REMOTE].id : 0; p[1] = remLed; p[2] = remSnd;
}
void buildD5(uint8_t* d) {
  d[0] = 0xD5; d[1] = NODE_ID; wr32(&d[2], appliedRev);
  d[6] = slots[SL_REMOTE].active ? slots[SL_REMOTE].id : 0;
  d[7] = effPattern;
  d[8] = effOrigin;                                              // 0 base, 1 remoto, 2 haz local
  d[9] = (effLedAct ? 1 : 0) | (effSndAct ? 2 : 0) | (p08Enabled ? 4 : 0) | (slots[SL_LOCAL].active ? 8 : 0);
  wr32(&d[10], d[6] ? slots[SL_REMOTE].token : 0);
}

// D7 (14 B): estado del haz entrante. Estados 0..3 => beam=2; AVAILABLE => beam 0/1 confirmado.
void buildD7(uint8_t* d) {
  d[0] = 0xD7; d[1] = NODE_ID; d[2] = SOURCE_ID;
  wr32(&d[3], lkRev); wr32(&d[7], bootId);
  d[11] = lkMode; d[12] = lkState;
  d[13] = (lkState == LK_AVAILABLE) ? stBeam : 2;
}

// Un reporte solo se da por enviado si entro en la cola de TX (si no, se reintenta en el siguiente ciclo).
bool sendS() {
  char b[24];
  snprintf(b, sizeof(b), "S,%d,%d,%d,%d,%d", NODE_ID, stBeam, stLaser, manLed, manBz);
  if (!txText(b)) return false;
  stateDirty = false; return true;
}
bool sendO()  { char b[24]; uint8_t o[3]; buildO(o); snprintf(b, sizeof b, "O,%d,%d,%d,%d", NODE_ID, o[0], o[1], o[2]); if (!txText(b)) return false; memcpy(lastO, o, 3); return true; }
bool sendP()  { char b[24]; uint8_t p[3]; buildP(p); snprintf(b, sizeof b, "P,%d,%02d,%d,%d", NODE_ID, p[0], p[1], p[2]); if (!txText(b)) return false; memcpy(lastP, p, 3); return true; }
bool sendD5() { uint8_t d[14]; buildD5(d); if (!txPush(d, 14)) return false; memcpy(lastD5, d, 14); return true; }
bool sendD7() { uint8_t d[14]; buildD7(d); if (!txPush(d, 14)) return false; memcpy(lastD7, d, 14); lastD7At = nowMs(); return true; }

void sendAck(uint32_t id, int res, bool prio) {
  char b[24];
  if (prio) snprintf(b, sizeof b, "A,%08lX,0,P", (unsigned long)id);
  else      snprintf(b, sizeof b, "A,%08lX,%d", (unsigned long)id, res ? 1 : 0);
  txFront(b);
  Serial.printf("[TX] %s\n", b);
}

void evService(uint32_t now) {
  if (evN == 0 || !bleConnected || !bleSubscribed) return;
  if (evSentOnce && (uint32_t)(now - evSentAt) < EV_RETRY_MS) return;
  if (txFree() < 4) return;
  const Ev& e = evq[0];
  uint8_t d[15];
  d[0] = 0xD2; d[1] = NODE_ID; wr32(&d[2], e.boot); wr32(&d[6], e.seq); d[10] = e.phase;
  wr32(&d[11], (uint32_t)(now - e.t));                    // ageMs desde la transicion
  if (txPush(d, 15)) { evSentOnce = true; evSentAt = now; }
}

void reportService() {
  if (!bleConnected || !bleSubscribed) return;
  uint32_t now = nowMs();
  if (helloPending) {
    if (txFree() < 8) return;
    helloPending = false;
    char v[16]; snprintf(v, sizeof v, "V,%d,2,1F", NODE_ID);
    txText(v);
    sendS(); sendO(); sendP(); sendD5(); sendD7();     // orden del contrato: V, S, O, P/D5, D7 y luego los D2
    lastReport = now; evSentOnce = false; d7Force = false;
    return;
  }
  // D7 tiene capacidad reservada: sale aunque otros reportes esperen; los ACK entran por txFront.
  {
    uint8_t d7[14]; buildD7(d7);
    bool due = (uint32_t)(now - lastD7At) >= HEARTBEAT_MS;
    if ((d7Force || due || memcmp(d7, lastD7, 14)) && txFree() >= 2) { if (sendD7()) d7Force = false; }
  }
  if (txFree() < 6) return;
  bool hb = (uint32_t)(now - lastReport) >= HEARTBEAT_MS;
  uint8_t o[3], p[3], d5[14];
  buildO(o); buildP(p); buildD5(d5);
  if (stateDirty || hb)                       sendS();
  if (hb || memcmp(o, lastO, 3))              sendO();
  if (hb || memcmp(p, lastP, 3))              sendP();
  if (hb || memcmp(d5, lastD5, 14))           sendD5();
  if (hb) lastReport = now;
  evService(now);
}

class ServerCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& info) override {
    bleConnected = true;
  }
  void onDisconnect(NimBLEServer* s, NimBLEConnInfo& info, int reason) override {
    bleConnected = false;
    bleSubscribed = false;
    txResetReq = true;
  }
};

class TxCb : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic* c, NimBLEConnInfo& info, uint16_t subValue) override {
    bool on = (subValue & 1);
    bleSubscribed = on;
    if (on) helloPending = true;
  }
};

class RxCb : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& info) override {
    NimBLEAttValue v = c->getValue();
    RxMsg m;
    size_t n = v.size();
    m.len = n > 255 ? 255 : (uint8_t)n;
    size_t copy = n < sizeof(m.d) ? n : sizeof(m.d);
    memcpy(m.d, v.data(), copy);
    xQueueSend(rxQ, &m, 0);
  }
};

// ================= CACHE DE ACK POR cmdId =================
CEntry cache[CACHE_N];

// Incoming command decoding (lines 901-1063)
// Devuelve 1 aplicado, 0 rechazado, 2 rechazado por prioridad
int applyText(const uint8_t* a, int alen) {
  char t = (char)a[0];
  if (alen == 3) {
    if (t == 'B' && isdigit(a[1]) && isdigit(a[2])) {
      int v = (a[1] - '0') * 10 + (a[2] - '0');
      if (v == 0) { manualBuzzerStop(); return 1; }          // B00: solo cancela el sonido manual
      if (v > 8) return 0;
      if (patternBusy(nowMs())) return 2;                    // B01..B08 con alerta: ACK 0,P, sin cola
      manBz = v; manBzStart = nowMs(); stateDirty = true;    // un solo ciclo, no bloqueante
      return 1;
    }
#if FMR_BENCH_P
    if (t == 'P' && isdigit(a[1]) && isdigit(a[2])) {
      int id = (a[1] - '0') * 10 + (a[2] - '0');
      if (id > 8) return 0;
      uint32_t now = nowMs();
      Slot& s = slots[SL_REMOTE];
      if (id == 0) { s.active = false; return 1; }
      s.active = true; s.id = id; s.startAt = now; s.token = 0xB3C00000u | id;
      s.ledPersist = !(id == 1 || id == 4); s.ledEnd = now + 5000;
      s.snd = (id == 3 || id == 6) ? 2 : 1; s.sndOff = 0; s.sndEnd = now + SEQ_TOTAL[id];
      return 1;
    }
#endif
    return 0;
  }
  if (alen != 2 || !isdigit(a[1])) return 0;
  int v = a[1] - '0';
  switch (t) {
    case 'L': if (v > 1) return 0; if (v) doLaserOn(); else doLaserOff(); return 1;
    case 'R': if (v > 8) return 0; manLed = v; stateDirty = true; return 1;   // se guarda aunque domine una alerta
    case 'Q':
      if (v > 1) return 0;
      if ((v == 1) != p08Enabled) { p08Enabled = (v == 1); persistP08(); }
      if (p08Enabled) {
#if FMR_Q1_OPENS_ON_BLOCKED
        if (supDis && !supD3 && stBeam == 1 && !slots[SL_LOCAL].active) openIncident(false);
        supDis = false;
#endif
      }
      return 1;
    default: return 0;
  }
}

void handleText(const uint8_t* d, uint8_t n) {
  // Formato estricto: C,XXXXXXXX,YY (13) o C,XXXXXXXX,YYY (14)
  if ((n != 13 && n != 14) || d[1] != ',' || d[10] != ',') { Serial.println("  formato invalido, ignorado"); return; }
  uint32_t id = 0;
  for (int i = 0; i < 8; i++) {
    uint8_t c = d[2 + i];
    if (!isxdigit(c)) { Serial.println("  cmdId invalido, ignorado"); return; }
    id = (id << 4) | (isdigit(c) ? c - '0' : (toupper(c) - 'A' + 10));
  }
  if (id == 0) { sendAck(0, 0, false); return; }
  const uint8_t* act = &d[11];
  int alen = n - 11;
  if (cacheReplay(id, K_TEXT, act, alen)) return;
  if (lkRecValid && lkRec.id == id) { Serial.println("  cmdId usado por el ultimo D6: rechazado"); sendAck(id, 0, false); return; }
  if (rejectIfCacheFull(id)) return;
  int r = applyText(act, alen);
  cacheAdd(id, K_TEXT, act, alen, r == 1, r == 2);
  sendAck(id, r == 1, r == 2);
}

// ---- D1: instantanea del patron remoto ----
bool d1Valid(uint8_t pat, uint32_t tok, uint16_t ledRem, uint16_t sndRem, uint8_t flags) {
  if (flags & 0xF8) return false;
  if (pat > 8) return false;
  bool ledP = flags & 1, rep = flags & 2, auth = flags & 4;
  if (pat == 0) return tok == 0 && ledRem == 0 && sndRem == 0 && flags == 0;
  if (tok == 0) return false;
  if (pat == 1 || pat == 4) { if (ledP || ledRem < 1 || ledRem > 5000) return false; }
  else { if (!ledP || ledRem != 0) return false; }
  if (sndRem > SEQ_TOTAL[pat]) return false;
  if (rep) { if ((pat != 3 && pat != 6) || !auth || sndRem != 0) return false; }
  return true;
}

void handleD1(const uint8_t* d) {
  uint32_t id = rd32(&d[1]), rev = rd32(&d[5]), tok = rd32(&d[10]);
  uint8_t pat = d[9], flags = d[18];
  uint16_t ledRem = rd16(&d[14]), sndRem = rd16(&d[16]);
  uint32_t now = nowMs();
  if (id == 0) { Serial.println("  D1 con cmdId 0, ignorado"); return; }

  CEntry* e = cacheFind(id);
  if (e) {
    e->t = nowMs();
    if (e->kind == K_D1 && e->plen == 19 && memcmp(e->p, d, 19) == 0) {      // mismo ID y payload
      sendAck(id, e->res, e->prio); return;
    }
    // Reintento que solo reduce plazos: se acepta sin reiniciar y se responde el resultado cacheado
    bool reduction = false;
    if (e->kind == K_D1 && e->plen == 19 && e->res == 1 && rd32(&e->p[5]) == rev && e->p[9] == pat &&
        rd32(&e->p[10]) == tok && e->p[18] == flags &&
        ledRem <= rd16(&e->p[14]) && sndRem <= rd16(&e->p[16])) reduction = true;
    if (reduction) {
      Slot& s = slots[SL_REMOTE];
      if (s.active && s.id == pat && s.token == tok) {
        if (!s.ledPersist) { uint32_t ne = now + ledRem; if (!reached(ne, s.ledEnd)) s.ledEnd = ne; }
        if (s.snd == 1)    { uint32_t ne = now + sndRem; if (!reached(ne, s.sndEnd)) s.sndEnd = ne; }
      }
      sendAck(id, e->res, e->prio);
    } else {
      Serial.println("  D1: mismo cmdId con otro payload, rechazado");
      sendAck(id, 0, false);
    }
    return;
  }

  if (lkRecValid && lkRec.id == id) { Serial.println("  D1: cmdId usado por el ultimo D6, rechazado"); sendAck(id, 0, false); return; }
  if (rejectIfCacheFull(id)) return;
  int res = 1;
  if (!d1Valid(pat, tok, ledRem, sndRem, flags)) res = 0;
  else if (rev == 0 || rev < appliedRev) res = 0;                  // revision antigua
  else if (rev == appliedRev) res = 0;                             // misma revision con otro ID
  if (res) {
    appliedRev = rev;
    prefs.begin("fmr", false); prefs.putUInt("rev", appliedRev); prefs.end();
    Slot& s = slots[SL_REMOTE];
    if (pat == 0) {
      s.active = false;                                            // P00: solo retira la capa remota
    } else if (s.active && s.id == pat && s.token == tok) {
      // misma notificacion con revision nueva: no se reinicia ni se repite sonido; solo se acortan plazos
      if (!s.ledPersist) { uint32_t ne = now + ledRem; if (!reached(ne, s.ledEnd)) s.ledEnd = ne; }
      if (s.snd == 1)    { uint32_t ne = now + sndRem; if (!reached(ne, s.sndEnd)) s.sndEnd = ne; }
    } else {
      s.active = true; s.id = pat; s.token = tok; s.startAt = now;
      s.ledPersist = (flags & 1); s.ledEnd = now + ledRem;
      if (flags & 2) { s.snd = 2; s.sndOff = 0; s.sndEnd = 0; }
      else if ((flags & 4) && sndRem > 0 && tok != csTok) {
        s.snd = 1; s.sndOff = SEQ_TOTAL[pat] - sndRem; s.sndEnd = now + sndRem;
      } else { s.snd = 0; s.sndOff = 0; s.sndEnd = 0; }
    }
  }
  cacheAdd(id, K_D1, d, 19, res, false);
  sendAck(id, res, false);
}

// ---- D3: resolver el incidente local de un token ----
void handleD3(const uint8_t* d) {
  uint32_t id = rd32(&d[1]), boot = rd32(&d[5]), seq = rd32(&d[9]);
  uint8_t key[8]; memcpy(key, &d[5], 8);
  if (id == 0) return;
  if (cacheReplay(id, K_D3, key, 8)) return;
  if (lkRecValid && lkRec.id == id) { Serial.println("  D3: cmdId usado por el ultimo D6, rechazado"); sendAck(id, 0, false); return; }
  if (rejectIfCacheFull(id)) return;
  int res = 0;
  Slot& s = slots[SL_LOCAL];
  if (boot == incBoot && s.active && seq == incSeq) {
    s.active = false;                                              // resuelto: se suprime hasta clear
    supD3 = true; lastResolvedSeq = seq; lastResolvedBoot = boot;
    evEnqueue(boot, seq, 2);
    res = 1;
    Serial.printf("[HAZ] incidente seq=%lu resuelto por D3\n", (unsigned long)seq);
  } else if (boot == lastResolvedBoot && seq == lastResolvedSeq && seq != 0) {
    res = 1;                                                       // ya estaba resuelto con ese token
  }
  cacheAdd(id, K_D3, key, 8, res, false);
  sendAck(id, res, false);
}

// Beam link coordination and command dispatch (lines 1065-1163)
// ---- D6: orden de disponibilidad del haz entrante (A -> receptor), 11 bytes ----
Snap snap;                                 // copia de trabajo (global: no se usa la pila)
void snapTake() {
  memcpy(snap.evq, evq, sizeof evq); snap.evN = evN; snap.evSentOnce = evSentOnce;
  snap.lkRec = lkRec; snap.lkRecValid = lkRecValid; snap.lkRev = lkRev; snap.lkMode = lkMode; snap.lkState = lkState;
  snap.local = slots[SL_LOCAL]; snap.incBoot = incBoot; snap.incSeq = incSeq;
  snap.lastResolvedBoot = lastResolvedBoot; snap.lastResolvedSeq = lastResolvedSeq; snap.supD3 = supD3; snap.supDis = supDis;
  snap.stBeam = stBeam; snap.candBeam = candBeam; snap.candSince = candSince; snap.invSince = invSince; snap.ldrFilt = ldrFilt;
}
void snapRestore() {
  memcpy(evq, snap.evq, sizeof evq); evN = snap.evN; evSentOnce = snap.evSentOnce;
  lkRec = snap.lkRec; lkRecValid = snap.lkRecValid; lkRev = snap.lkRev; lkMode = snap.lkMode; lkState = snap.lkState;
  slots[SL_LOCAL] = snap.local; incBoot = snap.incBoot; incSeq = snap.incSeq;
  lastResolvedBoot = snap.lastResolvedBoot; lastResolvedSeq = snap.lastResolvedSeq; supD3 = snap.supD3; supDis = snap.supDis;
  stBeam = snap.stBeam; candBeam = snap.candBeam; candSince = snap.candSince; invSince = snap.invSince; ldrFilt = snap.ldrFilt;
}

// Aplica un D6 ya validado. TODO O NADA: cierre (fase 4), registro D6 y token se guardan en UNA sola escritura NVS
// antes del ACK 1. Si la escritura falla la flash conserva el estado anterior y la RAM vuelve a la copia (ACK 0).
// Un corte de energia deja el estado anterior (Base A reintenta) o el nuevo completo (el reintento es un duplicado).
bool lkApply(uint32_t id, uint32_t rev, uint8_t src, uint8_t mode) {
  bool closing = (mode == 2) && slots[SL_LOCAL].active;
  snapTake();
  if (closing) {
    bool already = false;
    for (uint8_t i = 0; i < evN; i++) if (evq[i].boot == incBoot && evq[i].seq == incSeq && evq[i].phase == 4) already = true;
    if (!already && !evPushRaw(incBoot, incSeq, 4, EVP_STRICT)) {     // solo puede sacrificar eventos informativos (fase 3)
      snapRestore();
      Serial.println("  D6: cola D2 llena de cierres/inicios, no se puede retener la fase 4: rechazado");
      return false;
    }
  }
  lkRec.id = id; lkRec.rev = rev; lkRec.src = src; lkRec.mode = mode; lkRec.res = 1; lkRec.pad = 0;
  lkRecValid = true; lkRev = rev; lkMode = mode;
  if (closing) slots[SL_LOCAL].active = false;
  switch (mode) {
    case 0: lkState = LK_UNKNOWN; break;
    case 1: lkState = LK_INHIBITED; break;
    case 2: lkState = LK_SOURCE_OFF; supD3 = false; supDis = false; break;   // ciclo OFF/ON intencional: rearma
    default:                                                                 // 3: SOURCE_ON
      if (lkState != LK_AVAILABLE && lkState != LK_STABILIZING) { ldrReset(); lkState = LK_STABILIZING; }
      break;                                                                 // si ya estaba armado no se reinicia nada
  }
  if (lkState != LK_AVAILABLE) {
    candBeam = 2; candSince = 0;
    if (stBeam != 2) { stBeam = 2; stateDirty = true; }    // 0..3 => beam desconocido; sin onBeamChange (no cierra ni abre)
  }
  if (!persistAll()) {
    snapRestore();
    Serial.println("  D6: fallo al guardar el estado en NVS: rechazado, sin efectos");
    return false;
  }
  if (closing) Serial.printf("[HAZ] incidente seq=%lu cerrado por fuente apagada (D6 SOURCE_OFF)\n", (unsigned long)incSeq);
  Serial.printf("[ENLACE] rev=%lu mode=%u estado=%u\n", (unsigned long)rev, mode, lkState);
  return true;
}

void handleD6(const uint8_t* d) {
  uint32_t id = rd32(&d[1]), rev = rd32(&d[5]);
  uint8_t src = d[9], mode = d[10];
  if (id == 0) { Serial.println("  D6 con cmdId 0, ignorado"); return; }
  d7Force = true;                                            // ACK y D7 pueden llegar en cualquier orden, pero ambos salen

  CEntry* e = cacheFind(id);
  if (e) {
    e->t = nowMs();
    if (e->kind == K_D6 && e->plen == 11 && memcmp(e->p, d, 11) == 0) { sendAck(id, e->res, false); return; }
    Serial.println("  D6: cmdId ya usado con otro contenido, rechazado");
    sendAck(id, 0, false); return;
  }
  if (lkRecValid && lkRec.id == id) {                        // salio de la cache RAM pero sigue en NVS
    if (lkRec.rev == rev && lkRec.src == src && lkRec.mode == mode) sendAck(id, 1, false);
    else { Serial.println("  D6: colision con el ultimo D6 persistido, rechazado"); sendAck(id, 0, false); }
    return;
  }
  if (rejectIfCacheFull(id)) return;
  int res = 1;
  if (rev == 0 || src != SOURCE_ID || mode > 3) res = 0;     // invalido: sin efectos
  else if (rev <= lkRev) res = 0;                            // revision menor, o igual con otro ID/payload
  if (res && !lkApply(id, rev, src, mode)) res = 0;
  cacheAdd(id, K_D6, d, 11, res, false);
  sendAck(id, res, false);
}

void handleD4(const uint8_t* d) {
  evAck(rd32(&d[1]), rd32(&d[5]), d[9]);
}

void handleCommand(const uint8_t* d, uint8_t n) {
  if (n == 0) return;
  if (d[0] == 'C') { Serial.printf("[RX] %.*s\n", n > 24 ? 24 : n, (const char*)d); handleText(d, n); return; }
  Serial.printf("[RX] 0x%02X len=%u\n", d[0], n);
  if (d[0] == 0xD1 && n == 19) { handleD1(d); return; }
  if (d[0] == 0xD3 && n == 13) { handleD3(d); return; }
  if (d[0] == 0xD4 && n == 10) { handleD4(d); return; }
  if (d[0] == 0xD6 && n == 11) { handleD6(d); return; }
  Serial.println("  trama desconocida o de tamano invalido, ignorada");
}


// BLE startup and local service loop (lines 1186-1282)
// ================= SETUP / LOOP =================
void setup() {
  Serial.begin(115200);
  delay(1000);

  pinMode(PIN_LASER, OUTPUT);
  digitalWrite(PIN_LASER, LOW);                 // arranque seguro: laser apagado
  pinMode(PIN_R, OUTPUT); digitalWrite(PIN_R, LOW);
  pinMode(PIN_G, OUTPUT); digitalWrite(PIN_G, LOW);
  pinMode(PIN_B, OUTPUT); digitalWrite(PIN_B, LOW);
  gammaInit();
  pwmAttach(PIN_R, CH_R);
  pwmAttach(PIN_G, CH_G);
  pwmAttach(PIN_B, CH_B);
  rgbSet(0, 0, 0);
  buzzerInit();
  setTone(0);
  analogReadResolution(12);

  prefs.begin("fmr", false);
  p08Enabled = prefs.getBool("p08", true);
  appliedRev = prefs.getUInt("rev", 0);
  csTok = prefs.getUInt("cs", 0);
  uint32_t lasSaved = prefs.getUInt("las", 0);
  uint32_t bc = prefs.getUInt("boot", 0) + 1;   // contador de arranques persistente
  prefs.putUInt("boot", bc);
  prefs.end();
#if FMR_LASER_MOUNT_OK && FMR_LASER_BOOT_RESTORE
  if (lasSaved == 1) setLaser(true);            // restaura SOLO un encendido pedido y no revocado por L0
#endif
  (void)lasSaved;
  bootId = ((bc & 0xFFFF) << 16) | (esp_random() & 0xFFFF);
  if (bootId == 0) bootId = 1;
  stLoad();                                      // D6 (revision), incidente P08 activo y eventos D2 pendientes (bootId original)
#if FMR_BENCH_AUTOARM
  lkMode = 3; lkState = LK_STABILIZING;          // SOLO BANCO
#endif

  Serial.println();
  Serial.println("=== FMR Nodo " NODE_NAME " (V7 R4, BLE 2.1 cap. 1F) ===");
  Serial.printf("laser: arranque %s (MOUNT_OK=%d, BOOT_RESTORE=%d) | estado=%u\n", (FMR_LASER_MOUNT_OK && FMR_LASER_BOOT_RESTORE) ? "RESTAURA L1 guardado" : "SIEMPRE APAGADO", FMR_LASER_MOUNT_OK, FMR_LASER_BOOT_RESTORE, stLaser);
  Serial.printf("bootId=%08lX | P08 autonomo: %s | umbrales LDR: libre >= %d, cortado <= %d | fuente N%d | enlace %s\n",
                (unsigned long)bootId, p08Enabled ? "habilitado" : "deshabilitado", LDR_CLEAR_ABOVE, LDR_BLOCKED_BELOW,
                SOURCE_ID, lkState == LK_UNKNOWN ? "UNKNOWN (espera D6)" : "armando (banco)");
  Serial.printf("LDR %s | colores %s | ADC=0 se toma como %s\n", LDR_CALIBRATED == 1 ? "calibrado (medido)" : "umbrales heredados de N2 (no medidos en este nodo)",
                FMR_COLORS_CONTRACT ? "catalogo HEX V7" : "canales puros (banco)", FMR_LDR_INVALID_ON_ZERO ? "lectura invalida" : "oscuridad (corte)");
#if FMR_BENCH_AUTOARM
  Serial.println("*** FMR_BENCH_AUTOARM=1: SOLO BANCO. En produccion debe ser 0 (arranque en UNKNOWN). ***");
#endif
  Serial.printf("linkRev guardada=%lu (modo/estado arrancan UNKNOWN)\n", (unsigned long)lkRev);

  rxQ = xQueueCreate(8, sizeof(RxMsg));

  NimBLEDevice::init(NODE_NAME);
  NimBLEDevice::setPower(9);

  bleServer = NimBLEDevice::createServer();
  bleServer->setCallbacks(new ServerCb());

  NimBLEService* svc = bleServer->createService(SERVICE_UUID);
  txChar = svc->createCharacteristic(TX_UUID, NIMBLE_PROPERTY::NOTIFY);
  rxChar = svc->createCharacteristic(RX_UUID, NIMBLE_PROPERTY::WRITE);
  txChar->setCallbacks(new TxCb());
  rxChar->setCallbacks(new RxCb());
  svc->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->setName(NODE_NAME);
  adv->addServiceUUID(SERVICE_UUID);
  adv->start();

  Serial.println("Anunciandose como " NODE_NAME);
}

void loop() {
  updateBeam();                       // el LDR se mide siempre, haya o no BLE, patron o alarma
  outputsService();
  handleSerial();

  RxMsg m;
  while (xQueueReceive(rxQ, &m, 0) == pdTRUE) handleCommand(m.d, m.len > sizeof(m.d) ? 255 : m.len);

  reportService();
  txPump();

  unsigned long now = millis();
  if (!bleConnected && now - lastAdvCheck >= 1000) {
    lastAdvCheck = now;
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    if (!adv->isAdvertising()) {
      adv->start();
      Serial.println("Anunciando de nuevo...");
    }
  }

  delay(2);
}
