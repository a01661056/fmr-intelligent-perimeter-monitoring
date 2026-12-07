// Source excerpts from integration_runtime.h (Full V7).
// Original blocks are listed by source line. This file is for reading.

// UART integration and receive task (lines 3-124)
#include "fmr_transport.h"
#include "fmr_json.h"
#include "fmr_calibration.h"
// Esta capa se añade al sketch de Mike. BLE de nodos y WiFi conservan su implementación.
const char* baseActionFor(const char* a) {
  if(!strcmp(a,"mic_recalibrate"))return "MC";
  const char* fb[]={"rad_off","rad_on","mic_off","mic_on","N_off","N_on"};
  const char* uart[]={"R0","R1","M0","M1","N0","N1"};
  for(int i=0;i<6;i++) if(!strcmp(a,fb[i])) return uart[i];
  return nullptr;
}
bool authorizedRequester(const char* u) {
  return !strcmp(u,FMR_ADMIN_UID_1) || !strcmp(u,FMR_ADMIN_UID_2) || !strcmp(u,FMR_ADMIN_UID_3);
}
int64_t receptionEpoch() { timeval tv;gettimeofday(&tv,nullptr);return tv.tv_sec>1700000000 ? int64_t(tv.tv_sec)*1000+tv.tv_usec/1000 : 0; }
enum { BASE_RADAR, BASE_AUDIO, BASE_NFC, BASE_THRESHOLDS, BASE_HEALTH, BASE_FRAME_COUNT };
constexpr uint32_t BASE_SENSOR_TTL[BASE_HEALTH]={1800,3500,15000,15000};
struct BaseSnapshot {
  FmrMsg frame[BASE_FRAME_COUNT];
  uint32_t seq[BASE_FRAME_COUNT]={}, at[BASE_FRAME_COUNT]={};
  int64_t ts[BASE_FRAME_COUNT]={}, lastEpoch=0;
  uint32_t last=0, generation=0, frames=0;
  int64_t autonomousCalibrationEpoch=0;
  bool heard=false, bootKnown=false;
  uint16_t boot=0;
  uint8_t protocol=0;
};
BaseSnapshot bases[2];
portMUX_TYPE baseMux=portMUX_INITIALIZER_UNLOCKED;
struct BaseReply { FmrMsg message; uint16_t boot; int64_t epoch; uint32_t receivedAt; };
QueueHandle_t baseAckQ,eventQ;
struct SoundItem { FmrMsg msg; uint16_t boot; int64_t epoch; };
uint32_t droppedEvents=0, droppedAcks=0, wrongOrigin=0, noSessionEvents=0;
FmrParser localParser;
HardwareSerial stmUart(1);
bool uartEnabled=false;
std::atomic<bool> bConnected{false},bDiscoveryPending{false};
struct BasePending {
  bool used=false, calibrating=false;
  int8_t job=-1;
  uint8_t tries=0;
  uint32_t id=0, at=0, deadline=0;
  uint16_t boot=0;
  char action[3]={};
  FmrCalibrationProgress progress;
} basePending[2];

bool baseReady(int b) {
  if(b<0||b>1 || (b==0&&!uartEnabled) || (b==1&&!bConnected))return false;
  portENTER_CRITICAL(&baseMux);
  bool ok=bases[b].heard && uint32_t(millis()-bases[b].last)<15000;
  portEXIT_CRITICAL(&baseMux);return ok;
}
bool baseCanCalibrate(int b) {
  if (!baseReady(b)) return false;
  portENTER_CRITICAL(&baseMux);
  const bool supported = bases[b].bootKnown && bases[b].protocol == 2;
  portEXIT_CRITICAL(&baseMux);
  return supported;
}
bool acceptBase(const FmrMsg& m) {
  int b=m.base=='B';if(m.type=='C')return false;
  int64_t epoch=receptionEpoch();uint32_t now=millis();
  portENTER_CRITICAL(&baseMux);
  auto& s=bases[b];
  if(m.type=='K' && (!s.bootKnown || s.protocol!=2 || uint32_t(now-s.last)>=15000)){
    portEXIT_CRITICAL(&baseMux);
    return false;
  }
  if(s.heard && uint32_t(now-s.last)>=15000)s.bootKnown=false;
  s.heard=true;s.last=now;s.lastEpoch=epoch;s.generation++;s.frames++;
  int k=-1;
  switch(m.type){
    case 'R': k=BASE_RADAR;break;
    case 'M': k=BASE_AUDIO;break;
    case 'N': k=BASE_NFC;break;
    case 'T': if(s.bootKnown)k=BASE_THRESHOLDS;break;
    case 'H': k=BASE_HEALTH;break;
  }
  if(m.type=='H') {
    s.protocol=m.protocol;
    if(!s.bootKnown || s.boot!=m.bootId) {
      // Invalidar lecturas previas sin publicar radar vacío.
      s.boot=m.bootId;s.bootKnown=true;
      s.autonomousCalibrationEpoch=0;
      for(int i=0;i<BASE_HEALTH;i++){s.seq[i]++;s.ts[i]=0;s.at[i]=0;}
    }
  }
  if(k>=0){s.frame[k]=m;s.seq[k]++;s.at[k]=now;s.ts[k]=epoch;}
  if(m.type=='K' && !m.cmdId && m.calibrationState==1) {
    s.autonomousCalibrationEpoch=epoch;
    s.frame[BASE_THRESHOLDS]=m;
    s.frame[BASE_THRESHOLDS].type='T';
    s.seq[BASE_THRESHOLDS]++;
    s.at[BASE_THRESHOLDS]=now;
    s.ts[BASE_THRESHOLDS]=epoch;
  }
  bool known=s.bootKnown;uint16_t boot=s.boot;
  portEXIT_CRITICAL(&baseMux);
  if(m.type=='A' || (m.type=='K' && m.cmdId)) {
    if(!known)return false;
    const BaseReply reply{m,boot,epoch,now};
    if(xQueueSend(baseAckQ,&reply,0)!=pdTRUE){droppedAcks++;return false;}
  }
  if(m.type=='E') {
    if(!known){noSessionEvents++;return false;}
    SoundItem e{m,boot,epoch};if(xQueueSend(eventQ,&e,0)!=pdTRUE){droppedEvents++;return false;}
  }
  return true;
}
void uartReceiveTask(void*) {
  for(;;){
    int budget=1024;FmrMsg m;
    while(budget-- && stmUart.available()) {
      if(localParser.feed(stmUart.read(),m)==FMR_OK) {
        if(m.base!='A'||m.type=='C'){wrongOrigin++;continue;}
        acceptBase(m);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

// Persistent command recovery journal (lines 126-196)
// Diario de comandos NVS: relación persistente Firebase <-> hex y resultado pendiente de publicar.
// Cada entrada es un blob atómico; NO se sobreescribe una entrada no resuelta.
struct LegacyJournalEntry { char fb[28]; char cmd[9]; uint8_t dest,phase; };
struct JournalEntry { char fb[FBID_LEN]={};char cmd[9]={};uint8_t dest=0,phase=0; }; // 1 sin resultado,2 fallo,3 éxito,4 publicado
JournalEntry journal[32];Preferences prefs;SemaphoreHandle_t journalMutex;
uint32_t idNext=0,idEnd=0;bool storageOk=false;
uint32_t patternRevision[3]={}, beamRevision[3]={};
bool beamRevisionNew(int node,uint32_t revision){return revision>beamRevision[node];}
bool claimBeamRevision(int node,uint32_t revision){
  if(!storageOk || !beamRevisionNew(node,revision))return false;
  char key[5];snprintf(key,sizeof key,"br%d",node);
  if(prefs.putUInt(key,revision)!=4){storageOk=false;return false;}
  beamRevision[node]=revision;
  return true;
}
bool patternRevisionNew(int node,uint32_t revision){return revision>patternRevision[node];}
bool claimPatternRevision(int node,uint32_t revision){
  if(!storageOk || revision<=patternRevision[node])return false;
  char key[5];snprintf(key,sizeof key,"pr%d",node);
  if(prefs.putUInt(key,revision)!=4){storageOk=false;return false;}
  patternRevision[node]=revision;
  return true;
}
bool beamStoreRead(const char* key, void* data, size_t size) {
  xSemaphoreTake(journalMutex,portMAX_DELAY);
  const bool ok=storageOk && prefs.getBytesLength(key)==size && prefs.getBytes(key,data,size)==size;
  xSemaphoreGive(journalMutex);
  return ok;
}
bool beamStoreWrite(const char* key, const void* data, size_t size) {
  xSemaphoreTake(journalMutex,portMAX_DELAY);
  const bool ok=storageOk && prefs.putBytes(key,data,size)==size;
  xSemaphoreGive(journalMutex);
  return ok;
}
void journalKey(int i,char* out){snprintf(out,8,"j%02d",i);}
bool saveJournal(int i){char key[8];journalKey(i,key);return prefs.putBytes(key,&journal[i],sizeof(JournalEntry))==sizeof(JournalEntry);}
bool allocateManualId(char* out) {
  xSemaphoreTake(journalMutex,portMAX_DELAY);
  bool ok=storageOk && idNext<idEnd;
  if(ok)snprintf(out,9,"%08lX",(unsigned long)idNext++);
  xSemaphoreGive(journalMutex);return ok;
}
bool journalSeen(const char* id){for(auto& e:journal)if(e.phase&&!strcmp(e.fb,id))return true;return false;}
bool journalClaim(const char* id,int dest,char* out){
  if(!storageOk || journalSeen(id))return false;
  static uint8_t cursor=0;int slot=-1;for(int n=0;n<32;n++){int i=(cursor+n)%32;if(!journal[i].phase||journal[i].phase==4){slot=i;cursor=(i+1)%32;break;}}
  if(slot<0||!allocateManualId(out))return false;
  auto& e=journal[slot];e=JournalEntry{};strncpy(e.fb,id,FBID_LEN-1);memcpy(e.cmd,out,9);e.dest=dest;e.phase=1;
  if(!saveJournal(slot)){storageOk=false;return false;}return true;
}
void journalResult(const char* id,bool ok){for(int i=0;i<32;i++)if(!strcmp(journal[i].fb,id)&&journal[i].phase<4){
  uint8_t phase=ok?3:2;if(journal[i].phase!=phase){journal[i].phase=phase;if(!saveJournal(i))storageOk=false;}return;}}
void journalDone(const char* id,bool){for(int i=0;i<32;i++)if(!strcmp(journal[i].fb,id)){journal[i].phase=4;if(!saveJournal(i))storageOk=false;return;}}
void recoverJournal(){
  static uint32_t last=0;static int pos=0;
  if(millis()-last<5000)return;last=millis();
  for(int n=0;n<32;n++){
    int i=pos++%32;auto& e=journal[i];if(!e.phase||e.phase==4)continue;
    bool live=false;portENTER_CRITICAL(&jobMux);
    for(auto& j:jobs)if(j.state!=JOB_FREE&&!strcmp(j.fbId,e.fb))live=true;
    portEXIT_CRITICAL(&jobMux);if(live)continue;
    String resp;int c=firebaseRequestEx("GET",String("/commands/")+e.fb,"","",&resp);if(c!=200)return;
    JsonDocument d;if(deserializeJson(d,resp))return;const char* st=d["status"]|"";
    if(!strcmp(st,"completed")||!strcmp(st,"failed")){journalDone(e.fb,false);return;}
    // Reinicio antes del resultado: no retransmitir; jamás completed desde pending.
    const char* result=(e.phase==3 && !(e.dest&0x80) && !strcmp(st,"acknowledged"))?"completed":"failed";
    if((!strcmp(st,"pending")||!strcmp(st,"acknowledged"))&&setCmdStatus(e.fb,result)==200)journalDone(e.fb,false);
    return;
  }
}

// Versioned base publication (lines 198-237)
// Publicación con versiones: un HTTP lento nunca limpia una lectura posterior.
uint32_t publishedSeq[2][BASE_FRAME_COUNT]={}, publishedGeneration[2]={};
bool publishedOnline[2]={true,true};
std::atomic<uint32_t> basePublishAt[2]{};
void publishBases(){
  static uint32_t last=0;if(millis()-last<350)return;last=millis();
  static int64_t autonomousPublished[2]={};
  for(int b=0;b<2;b++){
    if(b==1 && !FMR_ENABLE_BASE_B)continue;
    BaseSnapshot s;portENTER_CRITICAL(&baseMux);s=bases[b];portEXIT_CRITICAL(&baseMux);
    const bool bridge=bConnected.load();
    bool online=s.heard && uint32_t(millis()-s.last)<15000 && (b==0?uartEnabled:bridge);
    JsonDocument d;
    d["health/stmOnline"]=online;
    d["health/capabilities/micRecalibrate"]=online && s.bootKnown && s.protocol==2;
    bool dirty=online!=publishedOnline[b] || s.generation!=publishedGeneration[b];
    if(!dirty)continue;
    if(s.lastEpoch) d["health/lastUartSeen"]=s.lastEpoch;
    if(s.autonomousCalibrationEpoch>autonomousPublished[b])
      d["mic/calibration/lastCalibrationAt"]=s.autonomousCalibrationEpoch;
    if(b==1){
      d["online"]=bridge;d["link/ble"]=bridge;
      if(s.lastEpoch)d["lastSeen"]=s.lastEpoch;
    }
    for(int k=0;k<BASE_FRAME_COUNT;k++){
      if(s.seq[k]==publishedSeq[b][k] || !s.ts[k])continue;
      const FmrMsg& m=s.frame[k];
      // No rejuvenecer snapshots retenidos durante cortes de red.
      if(k<BASE_HEALTH && uint32_t(millis()-s.at[k])>BASE_SENSOR_TTL[k])continue;
      fmrSensorPatch(d,m,s.ts[k]);
    }
    String body;serializeJson(d,body);d.clear();
    if(firebaseRequest("PATCH",b==0?"/devices/baseA":"/devices/baseB",body)==200){
      basePublishAt[b]=millis();
      for(int k=0;k<BASE_FRAME_COUNT;k++)publishedSeq[b][k]=s.seq[k];
      publishedGeneration[b]=s.generation;publishedOnline[b]=online;
      if(s.autonomousCalibrationEpoch>autonomousPublished[b])autonomousPublished[b]=s.autonomousCalibrationEpoch;
    }
  }
}

// Base B BLE transport and UART bridge service (lines 350-490)
void serviceBridgeWrite(){
  if(!bConnected || !bWrite){bridgeTx.size=0;bridgeWriteToken=0;return;}
  if(!bridgeTx.size)return;
  if(!basePending[1].used || int32_t(millis()-basePending[1].deadline)>=0){
    bridgeTx.size=0;bridgeWriteToken=0;return;
  }
  if(bridgeTx.waiting){
    const int result=bridgeWriteResult.load();
    if(result==B_GATT_WAITING)return;
    bridgeTx.waiting=false;
    if(result || ++bridgeTx.part>=(bridgeTx.size+16)/17){
      bridgeTx.size=0;bridgeWriteToken=0;return;
    }
  }
  const uint8_t count=(bridgeTx.size+16)/17;
  uint8_t packet[20]={bridgeTx.frameId,bridgeTx.part,count};
  const size_t offset=bridgeTx.part*17;
  const size_t len=std::min(size_t(17),bridgeTx.size-offset);
  memcpy(packet+3,bridgeTx.bytes+offset,len);
  if(!++bridgeWriteSerial)++bridgeWriteSerial;
  bridgeWriteToken=bridgeWriteSerial;
  bridgeWriteResult=B_GATT_WAITING;
  const int rc=ble_gattc_write_flat(bClient->getConnHandle(),bWrite->getHandle(),packet,len+3,
                                   bridgeFragmentDone,reinterpret_cast<void*>(uintptr_t(bridgeWriteSerial)));
  if(rc){++gattErrors;bridgeTx.size=0;bridgeWriteToken=0;}
  else bridgeTx.waiting=true;
}
struct BPacket { uint8_t len;uint8_t data[20]; };QueueHandle_t bPacketQ;
std::atomic<uint32_t> bPacketDrops{0};FmrAssembly bAssembly;
class BaseBCallbacks:public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient*,int reason) override {bConnected=false;bDropReason=reason;bDropped=true;}
} bCallbacks;
void discoverBaseB(const NimBLEAdvertisedDevice* d){
  if(!FMR_ENABLE_BASE_B || bConnected || bFound || bDiscoveryPending || int32_t(millis()-bRetryAt.load())<0)return;
  if(!d->isAdvertisingService(bService))return;
  portENTER_CRITICAL(&advertiseMux);
  if(!bFound && !bConnected){bAddress=d->getAddress();bFound=true;}
  portEXIT_CRITICAL(&advertiseMux);
}
void setupBaseB(){
#if FMR_ENABLE_BASE_B
  // La librería debe compilar con al menos cuatro conexiones; el perfil de build lo fija.
  static_assert(CONFIG_BT_NIMBLE_MAX_CONNECTIONS>=4,"Base B requiere >=4 conexiones NimBLE");
  bClient=NimBLEDevice::createClient();if(!bClient){Serial.println("[B] sin cliente BLE");return;}
  bClient->setClientCallbacks(&bCallbacks,false);bClient->setConnectionParams(24,40,0,400);bClient->setConnectTimeout(3000);
#endif
}
bool needBaseB(){return FMR_ENABLE_BASE_B && !bConnected;}
void loopBaseB(){
  if(!FMR_ENABLE_BASE_B)return;
  if(bDropped.exchange(false)){
    bAssembly.reset();bridgeTx.size=0;bridgeWriteToken=0;
    if(!bDiscoveryPending)bRetryAt=millis()+1500;
    portENTER_CRITICAL(&baseMux);bases[1].heard=false;bases[1].bootKnown=false;bases[1].generation++;portEXIT_CRITICAL(&baseMux);
    Serial.printf("[BLE B] desconectado motivo=%d\n",bDropReason.load());
  }
  if(!bConnected)return;
  BPacket p;FmrMsg m;uint8_t frame;
  for(uint8_t budget=0;budget<24 && xQueueReceive(bPacketQ,&p,0)==pdTRUE;++budget){
    if(!bConnected)continue;
    if(bAssembly.feed(p.data,p.len,millis(),m,frame) && acceptBase(m)){
      if((m.type=='E'||m.type=='A'||m.type=='K')&&bWrite){
        uint8_t ack[]={0xFF,frame};
        if(ble_gattc_write_flat(bClient->getConnHandle(),bWrite->getHandle(),ack,sizeof ack,fmrGattDone,nullptr))
          ++gattErrors;
      }
    }
  }
  bAssembly.expire(millis());
  serviceBridgeWrite();
}
bool writeBaseCommand(int b){
  auto& p=basePending[b];p.at=millis();p.tries++;
  char frame[129];size_t n=fmrBuildCommand(b?'B':'A',p.id,p.action,frame,sizeof(frame));if(!n)return false;
  Serial.printf("[UART %c] TX C id=%08lX action=%s intento=%u\n",b?'B':'A',(unsigned long)p.id,p.action,p.tries);
  if(!b)return uartEnabled && stmUart.write((const uint8_t*)frame,n)==n;
  if(!bConnected || !bWrite || n>sizeof bridgeTx.bytes)return false;
  // Each fragment awaits its GATT response. The STM32 A/K still completes the order.
  bridgeWriteToken=0;
  memcpy(bridgeTx.bytes,frame,n);
  bridgeTx.size=n;bridgeTx.frameId=bFrameId++;bridgeTx.part=0;bridgeTx.waiting=false;
  serviceBridgeWrite();
  return true;
}
void integrationLoop(){
  loopBaseB();
  BaseReply reply;
  while(xQueueReceive(baseAckQ,&reply,0)==pdTRUE){
    const auto& m=reply.message;
    auto& p=basePending[m.base=='B'];
    if(!p.used || p.id!=m.cmdId || p.boot!=reply.boot ||
       (p.calibrating && int32_t(reply.receivedAt-p.deadline)>=0))continue;
    if(m.type=='K'){
      if(!p.calibrating || !p.progress.report(m))continue;
      Serial.printf("[UART %c] K id=%08lX estado=%u\n",m.base,(unsigned long)m.cmdId,m.calibrationState);
      if(p.job>=0){
        portENTER_CRITICAL(&jobMux);
        auto& job=jobs[p.job];
        job.calReport=m;job.calReportState=m.calibrationState;job.calEpoch=reply.epoch;
        portEXIT_CRITICAL(&jobMux);
      }
    }else{
      Serial.printf("[UART %c] ACK id=%08lX result=%u\n",m.base,(unsigned long)m.cmdId,m.result);
      p.progress.acknowledge(fmrExecutionAck(m,m.base,p.id));
    }
    if((p.calibrating && p.progress.finished()) || (!p.calibrating && m.type=='A')){
      if(p.job>=0){
        if(p.calibrating){
          portENTER_CRITICAL(&jobMux);
          jobs[p.job].calFinalAck=true;
          portEXIT_CRITICAL(&jobMux);
        }
        finishJob(p.job,p.calibrating?p.progress.success():p.progress.accepted);
      }
      p.used=false;
    }
  }
  for(int b=0;b<2;b++){
    auto& p=basePending[b];if(!p.used)continue;
    portENTER_CRITICAL(&baseMux);
    const bool bootKnown=bases[b].bootKnown;
    const bool sameBoot=bootKnown&&bases[b].boot==p.boot;
    portEXIT_CRITICAL(&baseMux);
    if(p.calibrating){
      if(int32_t(millis()-p.deadline)>=0 || (bootKnown&&!sameBoot)){
        Serial.printf("[UART %c] MC sin confirmacion id=%08lX\n",b?'B':'A',(unsigned long)p.id);
        if(p.job>=0)finishJob(p.job,false);
        p.used=false;
      }else if(sameBoot && baseCanCalibrate(b) && p.tries<3 &&
               uint32_t(millis()-p.at)>=(p.progress.state==3?5000U:12000U)){
        writeBaseCommand(b); // same ID and boot only; STM32 replays its cached K/A.
      }
      continue;
    }
    if(!baseReady(b)||!sameBoot){if(p.job>=0)finishJob(p.job,false);p.used=false;continue;}
    if(uint32_t(millis()-p.at)>=2000){if(p.tries<3)writeBaseCommand(b);else{
      Serial.printf("[UART %c] timeout id=%08lX\n",b?'B':'A',(unsigned long)p.id);
      if(p.job>=0)finishJob(p.job,false);p.used=false;
    }}
  }
}
