import { NODE_IDS } from '../src/notificationCatalog.js';
import { entries } from '../src/realModels.js';
import { beamLinkReport, incomingBeamReading, timestampMs } from '../src/deviceTelemetry.js';
import { BEAM_EMITTER } from '../src/beamTopology.js';

const BEAM_COMMAND_WINDOW=15_000;
const RETRY_LIMIT=2;
const BEAM_ID=/^beam_(nodo[1-3])_([0-9A-F]{8})_([1-9][0-9]{0,9})$/;
export const BEAM_LASER_OFF='laser_off';
const endReasons={
  clear:'El nodo reportó el haz restablecido',
  resolved:'El nodo confirmó la resolución',
  [BEAM_LASER_OFF]:'Apagado intencional del láser',
};
const terminalConditions=Object.keys(endReasons);

function readEvent(id, event, now) {
  const match=BEAM_ID.exec(id);
  if(!match||event.type!=='beam_break'||event.node!==match[1]||event.bootId!==match[2]||
      event.beamSeq!==Number(match[3])||event.beamSeq>0xffffffff)return null;
  function time(field){
    const ts=timestampMs(event[field]);
    return ts!==null&&ts<=now+500?ts:null;
  }
  const startAt=time('startAt');
  const unknownAt=time('unknownAt');
  const laserOffAt=time('laserOffAt');
  const attributed=event.sourceNode===BEAM_EMITTER[event.node];
  const resolvedAt=time('resolvedAt');
  const legacyAlias=event.resolutionReason===BEAM_LASER_OFF;
  // Service timestamps are estimates from separate BLE deliveries. The validated token binds each phase.
  const [terminal]=[
    [BEAM_LASER_OFF,!attributed||legacyAlias&&resolvedAt!==laserOffAt?null:laserOffAt],
    ['clear',time('clearAt')],['resolved',legacyAlias?null:resolvedAt],
  ].filter(([,ts])=>ts!==null)
    .sort((a,b)=>a[1]-b[1])[0]??[];
  return {node:event.node,bootId:event.bootId,beamSeq:event.beamSeq,startAt,terminal,
    unverifiedClosure:laserOffAt!==null&&!attributed,
    unknown:unknownAt!==null&&(startAt===null||unknownAt>=startAt)};
}

export function updateBeamIncidents(state, input, now, open, resolve) {
  for(const [sourceEventId,raw] of entries(input.events)){
    const event=readEvent(sourceEventId,raw,now);
    if(!event)continue;
    let observed=state.runtime.beams[sourceEventId];
    if(observed?.terminal||event.startAt===null)continue;
    const category=state.public.categories.beam_break;
    const enabled=category?.enabled!==false&&!state.runtime.beamConfig[event.node]?.needsClear&&
      event.startAt>(category?.enabledSince??0);
    const closedByLaser=event.terminal===BEAM_LASER_OFF;
    const link=beamLinkReport(input.devices?.[event.node],event.node,now);
    const interruptedSync=['source_off','inhibited','stabilizing'].includes(link?.state);
    if(!observed){
      observed=state.runtime.beams[sourceEventId]={
        incidentId:'',
        heldWhileOff:enabled&&!event.terminal&&(interruptedSync||event.unverifiedClosure),
      };
      if(enabled&&!observed.heldWhileOff)openBeam();
    }else if(observed.heldWhileOff&&event.terminal){
      if(enabled)openBeam();
      delete observed.heldWhileOff;
    }
    if(!enabled&&!observed.incidentId&&!event.terminal&&!observed.suppressedIncidentId&&!event.unverifiedClosure){
      const id='incident_'+(++state.runtime.sequence);
      observed.suppressedIncidentId=id;
      const suppressed={id,autonomous:true,nodeIds:[event.node],beamToken:{bootId:event.bootId,beamSeq:event.beamSeq}};
      state.runtime.suppressedBeams[id]=suppressed;
      requestBeamResolution(suppressed,now,{category:true});
      delete observed.heldWhileOff;
    }
    function openBeam(){
      observed.incidentId=open('beam_break',{
        source:event.node,sourceEventId,nodeIds:[event.node],manual:false,autonomous:true,
        startedAt:event.startAt,detail:'El nodo reportó la interrupción del haz.',
        beamToken:{bootId:event.bootId,beamSeq:event.beamSeq},
      },!closedByLaser&&!observed.heldWhileOff);
    }
    const incident=state.public.incidents[observed.incidentId];
    if(event.terminal) {
      observed.terminal=event.terminal;
      const suppressed=state.runtime.suppressedBeams[observed.suppressedIncidentId];
      if(suppressed){
        delete state.runtime.outbox[suppressed.beamDelivery.commandId];
        delete state.runtime.suppressedBeams[suppressed.id];
      }
      if(incident){
        const delivery=incident.beamDelivery;
        const confirmedReason=event.terminal==='resolved'&&(delivery?.category?'Categoría deshabilitada':delivery?.reasonOnConfirm);
        resolve(incident.id,confirmedReason||endReasons[event.terminal],confirmedReason?delivery.uid:undefined);
        const finished=state.public.incidents[incident.id];
        finished.beamCondition=event.terminal;
        const priorDelivery=finished.beamDelivery;
        if(priorDelivery?.commandId)delete state.runtime.outbox[priorDelivery.commandId];
        if(closedByLaser){
          finished.beamResolutionCode=BEAM_LASER_OFF;
          finished.beamLaserOffEmitter=BEAM_EMITTER[event.node];
          if(priorDelivery&&['waiting','pending','acknowledged','awaiting_event','failed'].includes(priorDelivery.state)){
            finished.beamDelivery={...priorDelivery,state:'superseded',finishedAt:now};
          }
        }else if(priorDelivery||event.terminal==='resolved'){
          finished.beamDelivery={...priorDelivery,state:event.terminal==='clear'?'clear':'completed',finishedAt:now};
        }
      }
    } else if(incident){
      incident.beamCondition=event.unknown?'unknown':'blocked';
    }
  }
}

export function requestBeamResolution(incident,now,{category=false,uid,retry=false,reason}={}){
  const current=incident.beamDelivery;
  if(incident.beamResolutionCode===BEAM_LASER_OFF||terminalConditions.includes(incident.beamCondition))return;
  const reasonOnConfirm=current?.reasonOnConfirm??reason;
  const context={...(category||current?.category?{category:true}:{}),...(current?.uid||uid?{uid:current?.uid??uid}:{}),
    ...(reasonOnConfirm?{reasonOnConfirm}:{})};
  if(current&&(current.state!=='failed'||!retry)){
    if(category||reason)Object.assign(current,context);
    return;
  }
  incident.beamDelivery={state:'waiting',requestedAt:now,generation:(current?.generation??0)+1,...context};
}

function readDelivery(record, status, now){
  if(status==='completed')return 'completed';
  if(status==='failed'||(record.sentAt!=null&&now-record.sentAt>=BEAM_COMMAND_WINDOW))return 'failed';
  if(status==='acknowledged')return 'acknowledged';
  return record.commandId?'pending':'waiting';
}

export function reconcileBeamCommands(state,input,nodes,now) {
  const config=state.public.categories.beam_break??{enabled:true,revision:0};
  const incidents=[...Object.values(state.public.incidents),...Object.values(state.runtime.suppressedBeams)];
  const reconnected=new Set();
  for(const node of NODE_IDS){
    const health=nodes[node];
    const ready=health.online&&health.beamControl;
    const prior=state.runtime.beamConfig[node]??{};
    const reconnect=ready&&!prior.ready;
    if(reconnect)reconnected.add(node);
    const freshClear=ready&&incomingBeamReading(input.devices,node,now).beam==='clear'&&
      input.devices[node].beamLink.ts>=(config.enabledSince??0);
    const needsClear=!config.enabled||Boolean(prior.needsClear&&!freshClear);
    const enabled=config.enabled&&!needsClear;
    const changed=prior.configRevision!==config.revision||enabled!==(prior.enabled??config.enabled);
    const status=input.commands?.[prior.commandId]?.status;
    const failure=readDelivery(prior,status,now)==='failed';
    const retry=failure&&prior.attempt<RETRY_LIMIT;
    let next={...prior,ready,needsClear,enabled};
    if(changed&&!ready&&prior.commandId)delete state.runtime.outbox[prior.commandId];
    if(ready&&(changed||reconnect||retry)){
      if(prior.commandId)delete state.runtime.outbox[prior.commandId];
      const serial=(prior.serial??0)+1;
      const commandRevision=Math.max(prior.commandRevision??prior.configRevision??0,config.revision-1)+1;
      const id='v7_beam_config_'+node+'_'+serial;
      next={...next,serial,configRevision:config.revision,commandRevision,attempt:changed||reconnect?1:prior.attempt+1,
        commandId:id,sentAt:now};
      state.runtime.outbox[id]={device:node,action:enabled?'beam_alert_enable':'beam_alert_disable',
        configRevision:commandRevision,requestedBy:'notification-engine',status:'pending',createdAt:now,expiresAt:now+BEAM_COMMAND_WINDOW};
    }
    state.runtime.beamConfig[node]=next;
    state.public.beamConfig[node]={
      state:!health.online?'offline':!health.beamControl?'incompatible':config.enabled&&needsClear?'waiting':readDelivery(next,input.commands?.[next.commandId]?.status,now),
      enabled:config.enabled,
    };
  }

  for(const incident of incidents){
    let previous=incident.beamDelivery;
    if(!incident.autonomous||!previous||terminalConditions.includes(incident.beamCondition)||
      ['clear','completed','superseded'].includes(previous.state))continue;
    const node=incident.nodeIds[0],health=nodes[node];
    if(previous.state==='failed'){
      const retry=(previous.category||previous.reasonOnConfirm)&&health.online&&health.beamControl&&
        (reconnected.has(node)||(previous.attempt??0)<RETRY_LIMIT&&now-previous.finishedAt>=BEAM_COMMAND_WINDOW);
      if(!retry)continue;
      requestBeamResolution(incident,now,{retry:true});
      previous=incident.beamDelivery={...incident.beamDelivery,attempt:reconnected.has(node)?0:previous.attempt};
    }
    const status=input.commands?.[previous.commandId]?.status;
    const waitForEvent=previous.category||previous.reasonOnConfirm;
    if(status==='completed'&&!waitForEvent){
      incident.beamDelivery={...previous,state:'completed',finishedAt:now};
    }else if(status==='completed'&&now-(previous.sentAt??now)<60_000){
      incident.beamDelivery={...previous,state:'awaiting_event'};
    }else if(status==='completed'||!waitForEvent&&now-previous.requestedAt>=60_000||
      health.online&&!health.beamControl||readDelivery(previous,status,now)==='failed'){
      incident.beamDelivery={...previous,state:'failed',finishedAt:now,reason:health.online&&!health.beamControl?'Firmware sin control P08 confirmado':'Sin confirmación del nodo'};
    }else if(!previous.commandId&&health.online&&health.beamControl){
      const commandId='v7_beam_resolve_'+incident.id+'_'+previous.generation;
      incident.beamDelivery={...previous,state:'pending',commandId,sentAt:now,attempt:(previous.attempt??0)+1};
      state.runtime.outbox[commandId]={
        device:node,action:'beam_alert_resolve',incidentId:incident.id,requestedBy:'notification-engine',
        bootId:incident.beamToken.bootId,beamSeq:incident.beamToken.beamSeq,
        status:'pending',createdAt:now,expiresAt:now+BEAM_COMMAND_WINDOW,
      };
    }else if(status==='acknowledged'){
      incident.beamDelivery={...previous,state:'acknowledged'};
    }
  }
}

export function localBeamWinner(incidents,node){
  return Object.values(incidents).find(incident=>incident.autonomous&&incident.nodeIds?.includes(node)&&
    incident.beamResolutionCode!==BEAM_LASER_OFF&&!terminalConditions.includes(incident.beamCondition)&&
    incident.beamDelivery?.state!=='completed');
}
