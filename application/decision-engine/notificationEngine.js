import { CATEGORIES, NODE_IDS, effectiveAccess } from '../src/notificationCatalog.js';
import { canManage, canRequest } from '../src/accessPolicy.js';
import { normalizeTracking } from '../src/trackingConfig.js';
import { adc, radarFrame } from '../src/baseTelemetry.js';
import { advanceTracks, fuseFrames } from '../src/radarTracking.js';
import { trackedPerson, updateNfc } from '../src/liveNfc.js';
import { isInsidePerimeter, perimeterNodes, PERIMETER_GEOMETRY } from '../src/perimeterGeometry.js';
import { entries, personnelFrom, tagsFrom } from '../src/realModels.js';
import { timestampMs } from '../src/deviceTelemetry.js';
import { pushPayload } from './pushPayload.js';
import { updateBeamIncidents, requestBeamResolution, reconcileBeamCommands } from './beamIncidents.js';
import { hardwareStatus, reconcileNodes, refreshRecalibrations, requestRecalibration } from './hardware.js';

const ACCESS_EXCEPTIONS = new Set(['lockdown','release']);

export function nearestNode(position) {
  const score = node => (node.x-position.x)**2 + (node.y-position.y)**2;
  return 'nodo' + [...perimeterNodes].sort((a,b) => score(a)-score(b) || a.id.localeCompare(b.id))[0].short;
}

export function initializeNotifications() {
  return {
    public: { mode:{value:'normal',revision:0}, categories:{}, incidents:{}, delivery:{}, recalibration:{}, targets:{}, beamConfig:{} },
    runtime: { sequence:0, tracker:{nextId:1,tracks:[]}, readers:{}, conditions:{}, sounds:{}, nodes:{}, played:{}, outbox:{}, beams:{}, suppressedBeams:{}, beamConfig:{} },
    requests:{}, receipts:{}, pushOutbox:{},
  };
}

// Keep Firebase's empty-object/array normalization out of the domain rules.
function restore(data) {
  const initial=initializeNotifications();
  const state={...initial,...structuredClone(data??{})};
  state.public={...initial.public,...state.public};
  state.runtime={...initial.runtime,...state.runtime};
  state.runtime.tracker.tracks=Object.values(state.runtime.tracker.tracks??{});
  return state;
}

function openIncident(state, key, now, data, queuePush=true) {
  const category=CATEGORIES[key];
  const id='incident_'+(++state.runtime.sequence);
  const incident={
    key, id, title:category.name, severity:category.severity, status:'active',
    createdAt:now, revision:1, ...data,
  };
  state.public.incidents[id]=incident;
  if(queuePush)state.pushOutbox[id]={
    ...pushPayload({incidentId:id,title:category.name,severity:category.severity}), createdAt:now, state:'queued',
  };
  return id;
}

function resolveIncident(state,id,now,reason,uid) {
  const incident=state.public.incidents[id];
  if (incident?.status!=='active') return;
  state.public.incidents[id]={...incident,status:'resolved',resolvedAt:now,resolutionReason:reason,
    ...(uid?{resolvedBy:uid}:{}),revision:incident.revision+1};
}

const disabledReason='Categoría deshabilitada';
const categoryEnabled=(state,key)=>ACCESS_EXCEPTIONS.has(key)||state.public.categories[key]?.enabled!==false;

function resolveDisabledIncidents(state,now){
  for(const incident of Object.values(state.public.incidents)){
    if(incident.status!=='active'||categoryEnabled(state,incident.key))continue;
    const uid=state.public.categories[incident.key].updatedBy;
    if(state.pushOutbox[incident.id]?.state==='queued')delete state.pushOutbox[incident.id];
    if(incident.key==='beam_break'&&incident.autonomous){
      requestBeamResolution(incident,now,{category:true,uid});
    }else{
      resolveIncident(state,incident.id,now,disabledReason,uid);
    }
  }
}

function resolveRequestedIncident(state,incident,now,reason,uid){
  if(incident.status!=='active'){
    if(incident.autonomous&&incident.beamDelivery?.state==='failed')requestBeamResolution(incident,now,{uid,retry:true});
    return;
  }
  if(incident.autonomous){
    requestBeamResolution(incident,now,{reason,uid,retry:true});
    return;
  }
  resolveIncident(state,incident.id,now,reason,uid);
}

function setMode(state,key,now,uid) {
  const old=state.public.mode;
  if(old.value===key)return;
  if(old.incidentId)resolveIncident(state,old.incidentId,now,'Modo sustituido',uid);
  const id=key!=='normal'&&categoryEnabled(state,key)
    ?openIncident(state,key,now,{source:'operador',manual:true,requestedBy:uid,nodeIds:NODE_IDS}):null;
  state.public.mode={value:key,revision:old.revision+1,changedAt:now,changedBy:uid,...(id?{incidentId:id}:{})};
}

function updateConditions(state, input, hardware, config, now) {
  const runtime=state.runtime;
  const frames=Object.entries(hardware.bases).map(([base,status])=>radarFrame(base,status,config.poses[base]));
  const freshBases=frames.filter(Boolean).map(frame=>frame.base);
  state.public.targets={};
  const signature=JSON.stringify([state.public.calibration?.revision??0,...frames]);
  if(runtime.frameSignature!==signature){
    const observations=fuseFrames(...frames,config);
    runtime.tracker=advanceTracks(runtime.tracker,observations,now,config);
    runtime.frameSignature=signature;
  }
  const profiles=personnelFrom(input.personnel);
  const tags=tagsFrom(input.nfcTags,profiles);
  const associations=updateNfc(runtime.tracker.tracks,runtime.readers,hardware.bases,tags,profiles,now,config);
  runtime.tracker.tracks=associations.tracks;
  runtime.readers=associations.readers;
  if (!freshBases.length) return; // Missing radar must not resolve incidents or discard pending NFC.

  const seen=new Set();
  for(const track of runtime.tracker.tracks){
    if(!track.visible || !track.sources?.some(base=>freshBases.includes(base)))continue;
    seen.add(track.id);
    const person=trackedPerson(track,tags,profiles);
    state.public.targets[track.id]={x:person.x,y:person.y,observedAt:track.ts,sources:track.sources,
      ...(person.profileId?{profileId:person.profileId}:{})};
    const inside=isInsidePerimeter(person);
    const allowed=effectiveAccess(person,state.public.mode.value);
    const key=inside?(person.identified?(allowed?'allowed_zone':'denied_zone'):allowed?'':'unknown_zone'):
      person.identified?'':'unknown_map';
    const condition=runtime.conditions[track.id];
    if(condition?.key===key) {
      condition.sources=track.sources;
      condition.observedAt=track.ts;
      continue; // Also suppresses an unrelated heartbeat after manual resolution.
    }
    if(condition?.id)resolveIncident(state,condition.id,now,'Cambió la condición de seguimiento');
    if(!key){delete runtime.conditions[track.id];continue;}
    const id=state.public.categories[key]?.enabled===false?'':openIncident(state,key,now,{
      source:'radar',trackId:track.id,manual:false,detail:'Trayectoria '+track.id,
      nodeIds:key==='unknown_map'?[nearestNode(track)]:NODE_IDS,
    });
    runtime.conditions[track.id]={key,id,sources:track.sources,observedAt:track.ts};
  }
  for(const [trackId,condition] of Object.entries(runtime.conditions)){
    if(seen.has(trackId)||!condition.sources?.every(base=>
      frames.some(frame=>frame?.base===base&&frame.ts>(condition.observedAt??0))))continue;
    if(runtime.tracker.tracks.some(track=>track.id===trackId&&now-track.ts<=config.trackAge))continue;
    if(condition.id)resolveIncident(state,condition.id,now,'Seguimiento finalizado con telemetría vigente');
    delete runtime.conditions[trackId];
  }
}

function updateSoundIncidents(state,input,bases,config,now) {
  const runtime=state.runtime;
  for (const [sourceId,sound] of entries(input.events)) {
    if(sound.type!=='sound'||!['baseA','baseB'].includes(sound.base)||
      !/^[0-9A-F]{4}$/.test(sound.bootId)||!/^[0-9A-F]{4}$/.test(sound.eventId)||
      sourceId!==[sound.base,sound.bootId,sound.eventId].join('_'))continue;
    const known=runtime.sounds[sourceId];
    if(sound.active===false||timestampMs(sound.endedAt)!==null){
      if(known?.id){
        const incident=state.public.incidents[known.id];
        if(incident&&!known.finished&&Number.isInteger(sound.durationMs))incident.detail=[incident.detail,'Duración '+sound.durationMs+' ms'].filter(Boolean).join(' · ');
        resolveIncident(state,known.id,now,'Fin reportado por la STM32');
      }
      if(known?.finished!==true)runtime.sounds[sourceId]={id:known?.id??'',finished:true};
      continue;
    }
    const startedAt=timestampMs(sound.startedAt);
    if(known||sound.active!==true||startedAt===null||startedAt>now+500||
      bases[sound.base].bootId!==sound.bootId||bases[sound.base].stm!=='online'||
      bases[sound.base].sensors.mic.enabled===false)continue;
    const category=state.public.categories.acoustic_event;
    const id=category?.enabled===false||startedAt<=(category?.enabledSince??0)?'':openIncident(state,'acoustic_event',now,{
      source:sound.base,sourceEventId:sourceId,startedAt,manual:false,
      ...(adc(sound.peak)?{detail:'Pico '+sound.peak+' RMS ADC'}:{}),nodeIds:[nearestNode(config.poses[sound.base])],
    });
    runtime.sounds[sourceId]={id,finished:false};
  }
}

function applyRequest(state, input, hardware, req, uid, requestId, now) {
  if(!canRequest(uid))throw Error('Esta cuenta no tiene permiso para ejecutar la solicitud.');
  const createdAt=timestampMs(req.createdAt);
  if(createdAt===null||createdAt>now+5000||now-createdAt>60_000)throw Error('La solicitud está vencida.');
  if(req.action==='category'&&Object.hasOwn(CATEGORIES,req.key)&&typeof req.enabled==='boolean'){
    const current=state.public.categories[req.key];
    if(ACCESS_EXCEPTIONS.has(req.key))throw Error('Usa el control de modo de acceso.');
    if((current?.enabled??true)===req.enabled)return;
    const enabledSince=req.enabled?now:current?.enabledSince;
    state.public.categories[req.key]={enabled:req.enabled,updatedAt:now,updatedBy:uid,revision:(current?.revision??0)+1,
      managedSince:current?.managedSince??(current?.enabled===false?current.updatedAt??now:now),...(enabledSince?{enabledSince}:{})};
    if(req.key==='beam_break'&&!req.enabled){
      for(const node of NODE_IDS)(state.runtime.beamConfig[node]??={}).needsClear=true;
    }
    resolveDisabledIncidents(state,now);
    return;
  }
  if(req.action==='calibration'&&canManage(uid)&&req.settings?.poses?.baseA&&req.settings?.poses?.baseB){
    const revision=(state.public.calibration?.revision??0)+1;
    state.public.calibration={settings:normalizeTracking(req.settings),updatedAt:now,updatedBy:uid,revision};
    return;
  }
  if(req.action==='mode'&&(req.key==='normal'||ACCESS_EXCEPTIONS.has(req.key))){
    if(req.confirmed!==true)throw Error('Confirma el cambio de modo.');
    return setMode(state,req.key,now,uid);
  }
  if(req.action==='resolve'&&typeof req.incidentId==='string'){
    if(!Object.hasOwn(state.public.incidents,req.incidentId))throw Error('El incidente no existe.');
    const incident=state.public.incidents[req.incidentId];
    return resolveRequestedIncident(state,incident,now,'Resolución manual',uid);
  }
  if(req.action==='resolve_all'&&req.confirmed===true){
    for(const incident of Object.values(state.public.incidents)){
      if(incident.status==='active')resolveRequestedIncident(state,incident,now,'Limpieza de notificaciones',uid);
    }
    return;
  }
  if(req.action==='activate'&&Object.hasOwn(CATEGORIES,req.key)&&!ACCESS_EXCEPTIONS.has(req.key)){
    if(!categoryEnabled(state,req.key))throw Error('La categoría está deshabilitada.');
    const category=CATEGORIES[req.key];
    if(category.severity==='critical'&&req.confirmed!==true)throw Error('Confirma la activación crítica.');
    if(category.target!=='all'&&!NODE_IDS.includes(req.node))throw Error('Selecciona un nodo para esta activación.');
    openIncident(state,req.key,now,{
      source:'operador',manual:true,requestedBy:uid,detail:'Activación manual por un operador',nodeIds:category.target==='all'?NODE_IDS:[req.node],
    });
    return;
  }
  if(req.action==='recalibrate'&&req.confirmed===true){
    return requestRecalibration({publicState:state.public,runtime:state.runtime,input,hardware:hardware.recalibration,now},req.base,uid,requestId);
  }
  throw Error('Solicitud no válida.');
}


export function stepNotifications(data,input,{now,hardwareEnabled=false,recalibrationEnabled=hardwareEnabled}){
  const state=restore(data);
  state.public.perimeter=PERIMETER_GEOMETRY;
  const config=normalizeTracking(state.public.calibration?.settings);
  const hardware=hardwareStatus(input,now,config,hardwareEnabled,recalibrationEnabled);
  refreshRecalibrations(state.public,input,now);
  resolveDisabledIncidents(state,now);
  const requests=entries(state.requests).flatMap(([uid,batch])=>entries(batch).map(([id,request])=>({id,request,uid})))
    .sort((a,b)=>(a.request.createdAt??0)-(b.request.createdAt??0)||a.id.localeCompare(b.id));
  for(const {uid,id,request} of requests){
      state.receipts[uid]??={};
      if(!state.receipts[uid][id]){
        try{
          applyRequest(state,input,hardware,request,uid,id,now);
          state.receipts[uid][id]={status:'accepted',processedAt:now};
        }catch(error){state.receipts[uid][id]={status:'rejected',processedAt:now,message:error.message};}
      }
      delete state.requests[uid][id];
  }
  if(state.public.calibration?.settings)updateConditions(state,input,hardware,normalizeTracking(state.public.calibration.settings),now);
  updateSoundIncidents(state,input,hardware.bases,config,now);
  updateBeamIncidents(state,input,now,
    (key,data,queuePush)=>openIncident(state,key,now,data,queuePush),
    (id,reason,uid)=>resolveIncident(state,id,now,reason,uid));
  reconcileBeamCommands(state,input,hardware.nodes,now);
  for(const incident of Object.values(state.public.incidents)){
    const duration=CATEGORIES[incident.key]?.resolveMs;
    if(duration&&now-incident.createdAt>=duration)resolveIncident(state,incident.id,now,'Confirmación terminada');
  }
  reconcileNodes(state.public,state.runtime,input,hardware.nodes,now);
  state.public.capabilities=hardware.recalibration;
  for (const [id,order] of Object.entries(state.runtime.outbox)){
    if(input.commands?.[id]||now>order.expiresAt)delete state.runtime.outbox[id];
  }
  return state;
}
