#pragma once

// BLE loop owns transactions. Firebase reads snapshots and publishes the result.
enum class LaserStep : uint8_t { Idle, Inhibiting, Switching, Syncing, Stabilizing };
enum class LaserReason : uint8_t { None, Incompatible, Offline, Timeout, Rejected, Expired, Uncertain, SyncFailed };
enum class LaserStatus : uint8_t { Empty, Inhibiting, Switching, Syncing, Stabilizing, Completed, Failed };

struct LaserRecord {
  char fbId[FBID_LEN]{};
  uint32_t actuatorId=0, linkId=0, revision=0;
  LaserStatus status=LaserStatus::Empty;
  LaserReason reason=LaserReason::None;
  bool offIssued=false, offConfirmed=false;
};
struct LaserWork {
  LaserStep step=LaserStep::Idle;
  FmrLinkProof proof;
  uint32_t deadline=0, retryAt=0, emitterSession=0, receiverSession=0, receiverBoot=0;
  int8_t job=-1;
  FmrLinkMode mode=FmrLinkMode::Unknown;
  bool on=false, sentActuator=false, local=false;
  int submitError=0;
};
struct LaserPublication {
  char id[FBID_LEN]{};
  uint32_t generation=0, revision=0, boot=0;
  LaserStatus status=LaserStatus::Empty;
  LaserReason reason=LaserReason::None;
};

LaserRecord laserRecord[NUM_NODES]{};
LaserWork laserWork[NUM_NODES]{};
LaserPublication laserPublication[NUM_NODES]{};
uint32_t linkRevision[NUM_NODES]{}, reconcileAt[NUM_NODES]{}, quarantineSession[NUM_NODES]{};
uint32_t synchronizedBoot[NUM_NODES]{}, synchronizedRevision[NUM_NODES]{};
FmrLinkMode synchronizedMode[NUM_NODES]{};
uint32_t laserPublished[NUM_NODES]{};
bool linkWasFresh[NUM_NODES]{};

constexpr const char* LASER_STATUS[]={"","inhibiting","switching","syncing","stabilizing","completed","failed"};
constexpr const char* LASER_REASONS[]={"none","incompatible","offline","timeout","rejected","expired","uncertain","sync_failed"};
constexpr const char* LINK_STATES[]={"unknown","inhibited","source_off","stabilizing","available"};
constexpr const char* LINK_NODE[]={"nodo1","nodo2","nodo3"};

bool saveLaserRecord(uint8_t emitter, const LaserRecord& record) {
  char key[4]={'l','j',char('0'+emitter),0};
  if(!beamStoreWrite(key,&record,sizeof record))return false;
  laserRecord[emitter]=record;
  const uint8_t receiver=fmrReceiverOf(emitter+1)-1;
  portENTER_CRITICAL(&nsMux);
  ns[receiver].sourceOffIntent=record.offConfirmed;
  ns[receiver].dirty=true;
  portEXIT_CRITICAL(&nsMux);
  return true;
}

void publishLaserStage(uint8_t emitter, LaserStatus status, LaserReason reason,
                       uint32_t revision=0, uint32_t boot=0) {
  if(!laserRecord[emitter].fbId[0])return;
  portENTER_CRITICAL(&jobMux);
  auto& p=laserPublication[emitter];
  memcpy(p.id,laserRecord[emitter].fbId,sizeof p.id);
  p.status=status;p.reason=reason;p.revision=revision;p.boot=boot;++p.generation;
  portEXIT_CRITICAL(&jobMux);
}

void loadLinkCoordinator() {
  for(uint8_t i=0;i<NUM_NODES;++i) {
    char key[4]={'l','r',char('0'+i),0};
    beamStoreRead(key,&linkRevision[i],sizeof linkRevision[i]);
    key[1]='j';
    auto& record=laserRecord[i];
    if (!beamStoreRead(key,&record,sizeof record) || !record.actuatorId ||
        uint8_t(record.status)>uint8_t(LaserStatus::Failed))continue;
    record.fbId[FBID_LEN-1]=0;
    if(record.status!=LaserStatus::Completed && record.status!=LaserStatus::Failed){
      record.status=LaserStatus::Failed;record.reason=LaserReason::Uncertain;
      saveLaserRecord(i,record);
    }
    const uint8_t receiver=fmrReceiverOf(i+1)-1;
    ns[receiver].sourceOffIntent=record.offConfirmed;
    if(!record.fbId[0] && record.status==LaserStatus::Failed)
      Serial.printf("[HAZ] N%u local id=%08lX recuperado motivo=%s\n",
        i+1u,(unsigned long)record.actuatorId,LASER_REASONS[uint8_t(record.reason)]);
    publishLaserStage(i,record.status,record.reason);
  }
}

NodeState linkSnapshot(uint8_t node) {
  portENTER_CRITICAL(&nsMux);
  const auto copy=ns[node];
  portEXIT_CRITICAL(&nsMux);
  return copy;
}

bool freshLinkTime(uint32_t now,uint32_t at) {
  return now-at<=FMR_LINK_FRESH_MS;
}
bool freshLaserS(const NodeState& node,uint32_t now) {
  return node.online && node.sKnown && freshLinkTime(now,node.sAt);
}
bool freshLinkD7(const NodeState& node,uint32_t now) {
  return node.online && node.linkKnown && freshLinkTime(now,node.linkAt);
}

bool addBeamLinkFields(JsonDocument& d,int i,const NodeState& receiver,const String& prefix) {
  const auto source=linkSnapshot(fmrSourceOf(i+1)-1);
  const uint32_t now=millis();
  const bool sourceFresh=freshLaserS(source,now);
  const bool receiverFresh=freshLinkD7(receiver,now);
  const bool compatible=FMR_BEAM_MAP_VERIFIED && source.beamLinkV21 && receiver.beamLinkV21;
  auto state=FmrLinkState::Unknown;
  const char* reason="sync_pending";
  if(!compatible)reason="incompatible";
  else if(!sourceFresh || !receiverFresh)reason="stale";
  else {
    const auto reported=receiver.link.state;
    if(reported==FmrLinkState::Inhibited){state=reported;reason="sync_pending";}
    else if(reported==FmrLinkState::Off && !source.laser && receiver.sourceOffIntent && receiver.linkProven){
      state=reported;reason="intentional_off";
    }else if(reported==FmrLinkState::Stabilizing && source.laser){
      state=reported;reason="stabilizing";
    }else if(reported==FmrLinkState::Available && source.laser && receiver.linkProven){
      state=reported;reason="none";
    }else if(receiver.link.mode==FmrLinkMode::On && reported==FmrLinkState::Unknown)reason="optical_unknown";
  }
  if(state==FmrLinkState::Unknown && receiver.linkFailed && compatible && sourceFresh && receiverFresh)
    reason="coordination_failed";

  const uint8_t beam=state==FmrLinkState::Available ? receiver.link.beam : 2;
  d[prefix+"beam"]=BEAM_TXT[beam];
  auto link=d[prefix+"beamLink"].to<JsonObject>();
  link["sourceNode"]=LINK_NODE[fmrSourceOf(i+1)-1];
  link["sourceLaser"]=sourceFresh ? (source.laser?"on":"off") : "unknown";
  link["state"]=LINK_STATES[uint8_t(state)];
  link["revision"]=receiver.linkKnown ? receiver.link.revision : 0;
  if(receiver.linkKnown){
    char boot[9];snprintf(boot,sizeof boot,"%08lX",(unsigned long)receiver.link.boot);
    link["receiverBootId"]=String(boot);
  }
  if(sourceFresh && receiverFresh && source.manualEpoch && receiver.linkEpoch)
    link["ts"]=source.manualEpoch<receiver.linkEpoch?source.manualEpoch:receiver.linkEpoch;
  else link["ts"][".sv"]="timestamp";
  link["reason"]=reason;
  return compatible && sourceFresh && receiverFresh;
}

void updateLinkReport(uint8_t node,const uint8_t* bytes,size_t len,uint32_t seq,uint32_t arrived) {
  auto old=linkSnapshot(node);
  FmrLinkReport report;
  if(!old.beamLinkV21 || !fmrDecodeD7(bytes,len,node+1,report))return;
  if(old.linkKnown && old.link.boot!=report.boot){
    // An unexpected epoch within one BLE session invalidates all outstanding proofs.
    markOffline(node);
    if(nodes[node].client)nodes[node].client->disconnect();
    return;
  }
  if(old.linkKnown && report.revision<old.link.revision)return;
  if(report.revision>linkRevision[node]){
    char key[4]={'l','r',char('0'+node),0};
    // Advance the high-water mark only when a newer revision is observed.
    if(!beamStoreWrite(key,&report.revision,sizeof report.revision)){
      portENTER_CRITICAL(&nsMux);
      ns[node].linkKnown=false;ns[node].linkProven=false;ns[node].dirty=true;
      portEXIT_CRITICAL(&nsMux);
      return;
    }
    linkRevision[node]=report.revision;
  }
  const int64_t currentEpoch=receptionEpoch();
  const int64_t epoch=currentEpoch?currentEpoch-uint32_t(millis()-arrived):0;
  portENTER_CRITICAL(&nsMux);
  auto& state=ns[node];
  if(!state.linkKnown || state.link.boot!=report.boot || state.link.revision!=report.revision ||
     state.link.mode!=report.mode)state.linkProven=false;
  state.link=report;state.linkKnown=true;state.linkAt=arrived;state.linkEpoch=epoch;state.dirty=true;
  portEXIT_CRITICAL(&nsMux);
  auto& work=laserWork[fmrSourceOf(node+1)-1];
  if(work.step==LaserStep::Switching || work.step==LaserStep::Idle)return;
  work.proof.addReport(report,work.mode,old.session,seq);
}

bool handleLinkAck(uint8_t node,const FmrNodeAck& ack,uint32_t seq) {
  if(ack.priority)return false;
  const uint32_t id=strtoul(ack.id,nullptr,16);
  const auto state=linkSnapshot(node);
  for(uint8_t emitter=0;emitter<NUM_NODES;++emitter){
    auto& work=laserWork[emitter];
    if(work.step==LaserStep::Idle)continue;
    const uint8_t target=work.step==LaserStep::Switching?emitter:fmrReceiverOf(emitter+1)-1;
    if(node!=target || !work.proof.addAck(id,state.session,seq,ack.success))continue;
    if(work.step==LaserStep::Switching){
      portENTER_CRITICAL(&nsMux);
      auto& n=ns[node];
      n.manualAckKnown=true;n.manualAckOk=ack.success;n.manualAckPriority=false;n.dirty=true;
      memcpy(n.manualAckId,ack.id,9);
      memcpy(n.manualAckAction,work.on?"L1":"L0",3);
      portEXIT_CRITICAL(&nsMux);
    }
    return true;
  }
  return false;
}

int fmrLinkWriteDone(uint16_t,const ble_gatt_error*,ble_gatt_attr*,void*) { return 0; }

int enqueueLinkWrite(uint8_t node,const uint8_t* bytes,size_t size){
  auto& n=nodes[node];
  if(!n.connected || !n.client || !n.rx || !n.rx->canWrite())return -1;
  return ble_gattc_write_flat(n.client->getConnHandle(),n.rx->getHandle(),bytes,size,fmrLinkWriteDone,nullptr);
}

bool startD6(uint8_t emitter,FmrLinkMode mode,const NodeState& receiver,uint32_t now){
  auto& work=laserWork[emitter];
  const uint8_t destination=fmrReceiverOf(emitter+1)-1;
  const uint32_t revision=fmrNextLinkRevision(linkRevision[destination],receiver.link.revision);
  char id[9];
  char key[4]={'l','r',char('0'+destination),0};
  if(!revision || !allocateManualId(id) || !beamStoreWrite(key,&revision,sizeof revision))return false;
  linkRevision[destination]=revision;
  portENTER_CRITICAL(&nsMux);
  ns[destination].linkProven=false;
  ns[destination].dirty=true;
  portEXIT_CRITICAL(&nsMux);
  work.mode=mode;
  work.proof={};
  work.proof.id=strtoul(id,nullptr,16);work.proof.revision=revision;
  work.proof.boot=receiver.link.boot;work.proof.session=receiver.session;
  work.retryAt=now;
  work.submitError=0;
  if(work.job>=0 || work.local){
    auto record=laserRecord[emitter];
    record.linkId=work.proof.id;record.revision=revision;
    record.status=work.step==LaserStep::Inhibiting?LaserStatus::Inhibiting:LaserStatus::Syncing;
    if(!saveLaserRecord(emitter,record))return false;
    publishLaserStage(emitter,record.status,LaserReason::None);
  }
  return true;
}

void finishLaser(uint8_t emitter,LaserReason reason,uint32_t now) {
  auto& work=laserWork[emitter];
  const uint8_t receiver=fmrReceiverOf(emitter+1)-1;
  const bool success=reason==LaserReason::None;
  if(!success)
    Serial.printf("[HAZ] N%u->N%u etapa=%u modo=%u id=%08lX intentos=%u ACK=%u D7=%u GATT=%d\n",
      emitter+1u,receiver+1u,unsigned(work.step),unsigned(work.mode),(unsigned long)work.proof.id,
      unsigned(work.proof.attempts),unsigned(work.proof.ack),unsigned(work.proof.report),work.submitError);
  if(!success && work.sentActuator && work.step==LaserStep::Switching){
    quarantineSession[emitter]=work.emitterSession;
    if(nodes[emitter].connected && linkSnapshot(emitter).session==work.emitterSession)
      nodes[emitter].client->disconnect();
  }
  portENTER_CRITICAL(&nsMux);
  ns[receiver].linkFailed=!success;
  ns[receiver].dirty=true;
  portEXIT_CRITICAL(&nsMux);
  if(work.job>=0 || work.local){
    auto record=laserRecord[emitter];
    record.status=success?LaserStatus::Completed:LaserStatus::Failed;
    record.reason=reason;
    if(!saveLaserRecord(emitter,record)){record.status=LaserStatus::Failed;record.reason=LaserReason::SyncFailed;}
    publishLaserStage(emitter,record.status,record.reason,work.proof.revision,work.proof.boot);
    if(work.local){
      Serial.printf("[HAZ] N%u->N%u L%u id=%08lX %s motivo=%s revision=%lu\n",
        emitter+1u,receiver+1u,work.on?1u:0u,(unsigned long)record.actuatorId,
        LASER_STATUS[uint8_t(record.status)],LASER_REASONS[uint8_t(record.reason)],
        (unsigned long)work.proof.revision);
    }else finishJob(work.job,record.status==LaserStatus::Completed);
  }else{
    Serial.printf("[HAZ] N%u->N%u reconciliacion %s motivo=%s revision=%lu\n",
      emitter+1u,receiver+1u,success?"confirmada":"pendiente",LASER_REASONS[uint8_t(reason)],
      (unsigned long)work.proof.revision);
  }
  work=LaserWork{};
  reconcileAt[emitter]=now+3000;
}

void beginLaser(uint8_t emitter,int job,bool on,uint32_t id,const char* fbId,uint32_t deadline){
  auto& work=laserWork[emitter];
  if(work.job>=0 || work.local){
    if(job>=0)finishJob(job,false);
    else Serial.printf("[HAZ] N%u ocupado\n",emitter+1u);
    return;
  }
  work=LaserWork{};
  const uint32_t now=millis();
  const auto source=linkSnapshot(emitter),receiver=linkSnapshot(fmrReceiverOf(emitter+1)-1);
  auto record=laserRecord[emitter];
  record.status=LaserStatus::Inhibiting;record.reason=LaserReason::None;
  record.linkId=0;record.revision=0;
  snprintf(record.fbId,sizeof record.fbId,"%s",fbId);
  record.actuatorId=id;
  work.job=job;work.local=job<0;work.on=on;work.deadline=deadline;
  work.emitterSession=source.session;work.receiverSession=receiver.session;work.receiverBoot=receiver.link.boot;
  if(!saveLaserRecord(emitter,record)){
    // Keep the command identity available for the Firebase failure report.
    laserRecord[emitter]=record;
    finishLaser(emitter,LaserReason::SyncFailed,now);return;
  }
  if(int32_t(now-work.deadline)>=0){finishLaser(emitter,LaserReason::Expired,now);return;}
  if(!FMR_BEAM_MAP_VERIFIED || !source.beamLinkV21 || !receiver.beamLinkV21){
    finishLaser(emitter,LaserReason::Incompatible,now);return;
  }
  if(!nodes[emitter].connected || !nodes[fmrReceiverOf(emitter+1)-1].connected ||
     !freshLaserS(source,now) || !freshLinkD7(receiver,now) || !freshLaserS(receiver,now)){
    finishLaser(emitter,LaserReason::Offline,now);return;
  }
  work.step=LaserStep::Inhibiting;
  // An already-off source only reconciles directly if its intentional OFF is durable.
  if(!work.on && !source.laser && record.offConfirmed)work.step=LaserStep::Syncing;
  const auto mode=work.step==LaserStep::Inhibiting?FmrLinkMode::Inhibit:FmrLinkMode::Off;
  if(!startD6(emitter,mode,receiver,now))finishLaser(emitter,LaserReason::SyncFailed,now);
}

void startLaserJob(uint8_t emitter,int job){
  const auto& order=jobs[job];
  beginLaser(emitter,job,order.act[1]=='1',strtoul(order.cmdId,nullptr,16),order.fbId,order.deadline);
}

void startSerialLaser(uint8_t emitter,bool on){
  if(nodeBusy(emitter) || laserWork[emitter].local){
    Serial.printf("[HAZ] N%u ocupado\n",emitter+1u);
    return;
  }
  char id[9];
  if(!allocateManualId(id)){
    Serial.printf("[HAZ] N%u sin ID persistente\n",emitter+1u);
    return;
  }
  beginLaser(emitter,-1,on,strtoul(id,nullptr,16),"",millis()+30000);
}

void printBeamLinks(){
  const uint32_t now=millis();
  Serial.printf("[HAZ] mapa=%u\n",unsigned(FMR_BEAM_MAP_VERIFIED));
  for(uint8_t emitter=0;emitter<NUM_NODES;++emitter){
    const uint8_t target=fmrReceiverOf(emitter+1)-1;
    const auto source=linkSnapshot(emitter), receiver=linkSnapshot(target);
    const bool d7=freshLinkD7(receiver,now);
    const bool ready=FMR_BEAM_MAP_VERIFIED && source.beamLinkV21 && receiver.beamLinkV21 &&
      nodes[emitter].connected && nodes[target].connected && freshLaserS(source,now) &&
      freshLaserS(receiver,now) && d7;
    Serial.printf("[HAZ] N%u->N%u cap=%s/%s S_laser=%s D7=%s haz=%s rev=%lu boot=%08lX prueba=%u\n",
      emitter+1u,target+1u,source.beamLinkV21?"1F":"-",receiver.beamLinkV21?"1F":"-",
      freshLaserS(source,now)?(source.laser?"on":"off"):"-",
      d7?LINK_STATES[uint8_t(receiver.link.state)]:"-",
      d7?BEAM_TXT[receiver.link.beam]:"-",
      (unsigned long)receiver.link.revision,(unsigned long)receiver.link.boot,
      unsigned(ready && receiver.linkProven));
  }
}

void tickLaser(uint8_t emitter,uint32_t now) {
  auto& work=laserWork[emitter];
  const uint8_t receiverId=fmrReceiverOf(emitter+1)-1;
  const auto source=linkSnapshot(emitter), receiver=linkSnapshot(receiverId);
  const bool fresh=FMR_BEAM_MAP_VERIFIED && source.beamLinkV21 && receiver.beamLinkV21 &&
    nodes[emitter].connected && nodes[receiverId].connected &&
    freshLaserS(source,now) && freshLaserS(receiver,now) && freshLinkD7(receiver,now);
  if(fresh!=linkWasFresh[receiverId]){
    linkWasFresh[receiverId]=fresh;
    portENTER_CRITICAL(&nsMux);ns[receiverId].dirty=true;portEXIT_CRITICAL(&nsMux);
  }
  if(work.step==LaserStep::Idle){
    if(!fresh || int32_t(now-reconcileAt[emitter])<0)return;
    if(quarantineSession[emitter] && quarantineSession[emitter]==source.session)return;
    auto record=laserRecord[emitter];
    if(record.offIssued && !record.offConfirmed && !source.laser){
      record.offConfirmed=true;
      if(!saveLaserRecord(emitter,record)){reconcileAt[emitter]=now+5000;return;}
    }else if(source.laser && (record.offConfirmed || record.offIssued)){
      record.offIssued=false;record.offConfirmed=false;
      if(!saveLaserRecord(emitter,record)){reconcileAt[emitter]=now+5000;return;}
    }
    const auto mode=source.laser?FmrLinkMode::On:record.offConfirmed?FmrLinkMode::Off:FmrLinkMode::Unknown;
    if(receiver.linkProven && synchronizedBoot[receiverId]==receiver.link.boot && synchronizedMode[receiverId]==mode &&
       synchronizedRevision[receiverId]==receiver.link.revision && receiver.link.mode==mode)return;
    work.step=LaserStep::Syncing;work.deadline=now+30000;
    work.emitterSession=source.session;work.receiverSession=receiver.session;work.receiverBoot=receiver.link.boot;
    if(!startD6(emitter,mode,receiver,now)){finishLaser(emitter,LaserReason::SyncFailed,now);return;}
  }
  if(int32_t(now-work.deadline)>=0){finishLaser(emitter,LaserReason::Expired,now);return;}
  if(!fresh || source.session!=work.emitterSession || receiver.session!=work.receiverSession ||
     receiver.link.boot!=work.receiverBoot){finishLaser(emitter,LaserReason::Offline,now);return;}
  if(work.proof.rejected){finishLaser(emitter,LaserReason::Rejected,now);return;}

  if(work.step==LaserStep::Inhibiting && work.proof.applied()){
    auto record=laserRecord[emitter];
    work.step=LaserStep::Switching;work.proof={};
    work.proof.id=record.actuatorId;work.proof.session=source.session;work.retryAt=now;work.submitError=0;
    record.status=LaserStatus::Switching;
    if(!saveLaserRecord(emitter,record)){finishLaser(emitter,LaserReason::SyncFailed,now);return;}
    publishLaserStage(emitter,record.status,LaserReason::None);
  }else if(work.step==LaserStep::Switching && work.proof.ack &&
           work.proof.current(source.session,source.sSeq) && bool(source.laser)==work.on){
    auto record=laserRecord[emitter];
    record.offIssued=!work.on;record.offConfirmed=!work.on;
    if(!saveLaserRecord(emitter,record)){finishLaser(emitter,LaserReason::SyncFailed,now);return;}
    work.step=LaserStep::Syncing;
    if(!startD6(emitter,work.on?FmrLinkMode::On:FmrLinkMode::Off,receiver,now)){
      finishLaser(emitter,LaserReason::SyncFailed,now);return;
    }
  }else if((work.step==LaserStep::Syncing || work.step==LaserStep::Stabilizing) && work.proof.applied()){
    if(work.mode!=FmrLinkMode::On || work.proof.available){
      synchronizedMode[receiverId]=work.mode;
      synchronizedRevision[receiverId]=work.proof.revision;
      synchronizedBoot[receiverId]=work.proof.boot;
      portENTER_CRITICAL(&nsMux);
      ns[receiverId].linkProven=true;ns[receiverId].dirty=true;
      portEXIT_CRITICAL(&nsMux);
      finishLaser(emitter,LaserReason::None,now);return;
    }
    if(work.step!=LaserStep::Stabilizing){
      work.step=LaserStep::Stabilizing;
      if(work.job>=0)publishLaserStage(emitter,LaserStatus::Stabilizing,LaserReason::None);
    }
    return;
  }
  if(work.step==LaserStep::Stabilizing || int32_t(now-work.retryAt)<0)return;
  if(work.proof.attempts>=FMR_LINK_ATTEMPTS){
    finishLaser(emitter,work.step==LaserStep::Switching && work.sentActuator
              ? LaserReason::Uncertain : LaserReason::Timeout,now);return;
  }

  if(!work.proof.attempts)work.proof.before=inboundSequence.load();
  const bool actuator=work.step==LaserStep::Switching;
  int result;
  if(actuator){
    char command[16];
    const int size=snprintf(command,sizeof command,"C,%08lX,L%u",
      (unsigned long)work.proof.id,work.on?1u:0u);
    result=enqueueLinkWrite(emitter,reinterpret_cast<const uint8_t*>(command),size);
  }else{
    uint8_t command[FMR_D6_SIZE];
    if(!fmrEncodeD6(receiverId+1,work.proof.id,work.proof.revision,emitter+1,work.mode,command)){
      finishLaser(emitter,LaserReason::SyncFailed,now);return;
    }
    result=enqueueLinkWrite(receiverId,command,sizeof command);
  }
  if(result){
    if(result!=work.submitError)
      Serial.printf("[HAZ] N%u->N%u GATT no encolado etapa=%u rc=%d\n",
        emitter+1u,receiverId+1u,unsigned(work.step),result);
    work.submitError=result;
    work.retryAt=now+100;
    return;
  }
  work.submitError=0;
  ++work.proof.attempts;
  work.retryAt=now+FMR_LINK_ATTEMPT_MS;
  if(actuator && !work.sentActuator){
    work.sentActuator=true;
    auto record=laserRecord[emitter];
    record.offIssued=!work.on;record.offConfirmed=false;
    if(!saveLaserRecord(emitter,record))finishLaser(emitter,LaserReason::SyncFailed,now);
  }else if(!actuator && work.proof.attempts==1){
    Serial.printf("[HAZ] N%u->N%u D6 modo=%u revision=%lu id=%08lX\n",
      emitter+1u,receiverId+1u,unsigned(work.mode),(unsigned long)work.proof.revision,
      (unsigned long)work.proof.id);
  }
}

void fillLaserStage(JsonObject object,uint8_t emitter,const LaserPublication& stage){
  object["commandId"]=stage.id;
  object["receiverNode"]=LINK_NODE[fmrReceiverOf(emitter+1)-1];
  object["state"]=LASER_STATUS[uint8_t(stage.status)];
  object["reason"]=LASER_REASONS[uint8_t(stage.reason)];
  object["ts"][".sv"]="timestamp";
}

bool writeLaserStage(uint8_t emitter,const LaserPublication& stage){
  JsonDocument doc;
  fillLaserStage(doc["laserCoordination"].to<JsonObject>(),emitter,stage);
  String body;serializeJson(doc,body);
  return firebaseRequest("PATCH",String("/devices/")+LINK_NODE[emitter],body)==200;
}

LaserPublication laserStageSnapshot(uint8_t emitter){
  portENTER_CRITICAL(&jobMux);
  const auto stage=laserPublication[emitter];
  portEXIT_CRITICAL(&jobMux);
  return stage;
}

void publishLaserUpdates(){
  for(uint8_t e=0;e<NUM_NODES;++e){
    auto stage=laserStageSnapshot(e);
    if(!stage.id[0] || laserPublished[e]==stage.generation)continue;
    if(stage.status==LaserStatus::Completed && stage.revision)continue; // Requires the current receiver report.
    if(stage.status==LaserStatus::Completed){
      String response;
      if(firebaseRequestEx("GET",String("/commands/")+stage.id,"","",&response)!=200)continue;
      JsonDocument order;
      if(deserializeJson(order,response))continue;
      if(strcmp(order["status"]|"","completed")){
        stage.status=LaserStatus::Failed;
        stage.reason=LaserReason::Uncertain;
      }
    }
    if(writeLaserStage(e,stage))laserPublished[e]=stage.generation;
  }
}

int publishLaserTerminal(int j){
  auto& job=jobs[j];
  const uint8_t emitter=job.node,receiverId=fmrReceiverOf(emitter+1)-1;
  auto stage=laserStageSnapshot(emitter);
  if(strcmp(stage.id,job.fbId))return job.state==JOB_FAIL?setCmdStatus(job.fbId,"failed"):LASER_REPORT_DEFERRED;
  JsonDocument patch;
  if(stage.status==LaserStatus::Completed && job.state==JOB_OK){
    const uint32_t now=millis();
    const auto source=linkSnapshot(emitter),receiver=linkSnapshot(receiverId);
    const bool on=job.act[1]=='1';
    const bool evidence=FMR_BEAM_MAP_VERIFIED && source.beamLinkV21 && receiver.beamLinkV21 &&
      freshLaserS(source,now) && freshLaserS(receiver,now) && freshLinkD7(receiver,now) &&
      source.manualEpoch && receiver.manualEpoch && receiver.linkEpoch &&
      bool(source.laser)==on && receiver.linkProven && receiver.link.boot==stage.boot &&
      receiver.link.revision==stage.revision &&
      receiver.link.state==(on?FmrLinkState::Available:FmrLinkState::Off);
    if(int32_t(now-job.deadline)>=0 || !evidence){
      stage.status=LaserStatus::Failed;
      stage.reason=int32_t(now-job.deadline)>=0?LaserReason::Expired:LaserReason::Uncertain;
      portENTER_CRITICAL(&jobMux);
      job.state=JOB_FAIL;
      auto& live=laserPublication[emitter];
      live.status=stage.status;live.reason=stage.reason;stage.generation=++live.generation;
      portEXIT_CRITICAL(&jobMux);
    }else{
      const String receiverPath=String("devices/")+LINK_NODE[receiverId]+"/";
      const String sourcePath=String("devices/")+LINK_NODE[emitter]+"/";
      addBeamLinkFields(patch,receiverId,receiver,receiverPath);
      patch[receiverPath+"lastSeen"]=receiver.manualEpoch;
      patch[sourcePath+"lastSeen"]=source.manualEpoch;
      patch[sourcePath+"laser"]=on;
      if(int32_t(millis()-job.deadline)>=0)return LASER_REPORT_DEFERRED;
    }
  }
  const String statusPath=String("commands/")+job.fbId+"/status";
  patch[statusPath]=(job.state==JOB_OK?"completed":"failed");
  const String coordination=String("devices/")+LINK_NODE[emitter]+"/laserCoordination";
  fillLaserStage(patch[coordination].to<JsonObject>(),emitter,stage);
  String body;serializeJson(patch,body);
  const int code=firebaseRequest("PATCH","/",body);
  if(code==200)laserPublished[emitter]=stage.generation;
  // Within the window, a rejected publish may succeed with a fresher S/D7 report.
  if(job.state==JOB_OK && code!=200)return LASER_REPORT_DEFERRED;
  return code;
}
