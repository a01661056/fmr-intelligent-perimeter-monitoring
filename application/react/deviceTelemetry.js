import { BEAM_EMITTER, BEAM_RECEIVER, BEAM_LINK_STATES, BEAM_LINK_REASONS, BEAM_SOURCE_STATES, LASER_COORDINATION_STATES, LASER_COORDINATION_REASONS, LASER_COMMAND_WINDOW, beamNodeName } from './beamTopology.js';

export const STALE_AFTER_MS=10_000;
// Canonical firmware keys; Spanish/short node keys are accepted for existing fixtures.
export const DEVICE_KEYS={a:['baseA'],b:['baseB'],n1:['node1','nodo1','n1'],n2:['node2','nodo2','n2'],n3:['node3','nodo3','n3']};
export function timestampMs(value){
 if(typeof value!=='number'&&typeof value!=='string')return null;
 if(typeof value==='string'&&!value.trim())return null;
 const numeric=Number(value),ms=Number.isFinite(numeric)?(numeric<1e12?numeric*1000:numeric):Date.parse(value);
 return Number.isFinite(ms)&&ms>0&&ms<=8.64e15?ms:null;
}
export function telemetryFor(id,data,{now=Date.now(),user=false,phase='loading',linked=false}={}){
 const key=DEVICE_KEYS[id]?.find(k=>data&&Object.hasOwn(data,k)),record=key?data[key]:null;
 const lastSeen=timestampMs(record?.lastSeen),age=lastSeen===null?null:now-lastSeen;
 const rawRssi=record?.rssi,rssi=(typeof rawRssi==='number'||typeof rawRssi==='string'&&rawRssi.trim()!=='')&&Number.isFinite(Number(rawRssi))?Number(rawRssi):null;
 let label='Conectando',state='unknown',reason='Esperando datos de Firebase.';
 if(!user){label='Sin sesión';reason='Inicia sesión para consultar el estado real.'}
 else if(phase==='error'){label='Lectura no disponible';reason='No se pudo consultar /devices.'}
 else if(!linked){label='Sin enlace';reason='No hay conexión confirmada con Firebase.'}
 else if(phase!=='ready'){label='Esperando lectura'}
 else if(!record||typeof record!=='object'){label='Sin datos';reason='El equipo no tiene un registro disponible.'}
 else if(record.online===false){label='Sin conexión';state='offline';reason='El equipo reportó online: false.'}
 else if(lastSeen===null){label='Sin reporte válido';reason='Falta un lastSeen válido para confirmar conexión.'}
 else if(age < -30_000){label='Hora inconsistente';reason='El reporte tiene una fecha futura; revisa el reloj del emisor.'}
 else if(age>STALE_AFTER_MS){label='Sin conexión';state='offline';reason=`Más de ${STALE_AFTER_MS/1000} s sin reporte, aunque online indique true.`}
 else{label='Conectado';state='online';reason='Reporte reciente.'}
 return {state,label,reason,lastSeen,age,rssi,key};
}
export function reportAge(age){
 if(age===null)return 'Sin reporte';
 const seconds=Math.max(0,Math.floor(age/1000));
 if(seconds<60)return `Hace ${seconds} s`;
 if(seconds<3600)return `Hace ${Math.floor(seconds/60)} min`;
 if(seconds<86400)return `Hace ${Math.floor(seconds/3600)} h`;
 return `Hace ${Math.floor(seconds/86400)} días`;
}

const recent = (record,now) => record?.online===true&&freshTime(record.lastSeen,now);
function freshTime(value,now){
 const ts=timestampMs(value);
 return ts!==null&&now-ts<=STALE_AFTER_MS&&ts<=now+5000;
}

export function beamLinkReport(record,receiver,now){
 const link=record?.beamLink;
 if(!link||!Object.hasOwn(BEAM_EMITTER,receiver)||link.sourceNode!==BEAM_EMITTER[receiver]||
  !BEAM_LINK_STATES.includes(link.state)||!BEAM_LINK_REASONS.includes(link.reason)||
  !BEAM_SOURCE_STATES.includes(link.sourceLaser)||!Number.isInteger(link.revision)||
  link.revision<0||link.revision>0xffffffff||typeof link.ts!=='number'||!freshTime(link.ts,now)||
  (link.receiverBootId!==undefined&&!/^[0-9A-F]{8}$/.test(link.receiverBootId)))return null;
 if(link.state==='available'&&(link.sourceLaser!=='on'||!link.revision||!link.receiverBootId||!['clear','blocked'].includes(record.beam)))return null;
 if(link.state!=='available'&&record.beam!=='unknown')return null;
 if(link.state==='source_off'&&(link.sourceLaser!=='off'||link.reason!=='intentional_off'||!link.revision||!link.receiverBootId))return null;
 return link;
}

export function laserControlBlock(devices,source,now=Date.now()){
 const receiver=BEAM_RECEIVER[source];
 if(!receiver)return 'Enlace láser desconocido.';
 for(const id of ['baseA',source,receiver]){
  const name=id==='baseA'?'Base A':beamNodeName(id);
  const record=devices?.[id];
  if(!recent(record,now))return name+' sin conexión o sin reporte vigente.';
  if(record.capabilities?.beamLinkV21!==true)return name+' aún no confirma BLE 2.1.';
 }
 if(typeof devices[source].laser!=='boolean')return beamNodeName(source)+' aún no reporta el estado del láser.';
 if(!beamLinkReport(devices[receiver],receiver,now)?.receiverBootId)
  return 'Esperando un reporte vigente del haz entrante de '+beamNodeName(receiver)+'.';
 return null;
}

export function laserControlReady(devices,source,now){
 return laserControlBlock(devices,source,now)===null;
}

export function incomingBeamReading(devices,receiver,now=Date.now()){
 const expected=BEAM_EMITTER[receiver];
 const own=devices?.[receiver];
 const link=beamLinkReport(own,receiver,now);
 const sourceNode=link?.sourceNode??expected;
 const gateway=devices?.baseA;
 const source=devices?.[sourceNode];
 const unknown=reason=>({sourceNode,state:'unknown',beam:'unknown',reason});
 if(!recent(gateway,now)||!recent(own,now)||!recent(source,now))return unknown('stale');
 if([gateway,own,source].some(record=>record.capabilities?.beamLinkV21!==true))return unknown('incompatible');
 if(!link)return unknown('stale');
 if((link.state==='available'&&source.laser!==true)||(link.state==='source_off'&&source.laser!==false))return unknown('sync_pending');
 return {sourceNode,state:link.state,beam:own.beam,reason:link.reason};
}

export function beamDetectionStatus(beam,connected){
 if(!connected||beam?.state!=='available')return {label:'—'};
 return beam.beam==='clear'?{label:'Detectado',tone:'positive'}:{label:'No detectado',tone:'negative'};
}

export function incomingBeamLabel({state,beam,reason,sourceNode}){
 if(state==='source_off')return 'No disponible — láser del '+beamNodeName(sourceNode)+' apagado';
 if(state==='available')return 'Disponible · '+(beam==='blocked'?'Interrumpido':'Libre');
 if(state==='inhibited')return 'Inhibido · Sincronización pendiente';
 if(state==='stabilizing')return 'Estabilizando';
 if(reason==='incompatible')return 'Firmware incompatible';
 if(reason==='stale')return 'Estado desconocido · Sin reporte vigente';
 if(reason==='sync_pending')return 'Estado desconocido · Sincronización pendiente';
 if(reason==='coordination_failed')return 'Estado desconocido · Falló la coordinación';
 return 'Estado desconocido';
}

const coordinationLabels={
 inhibiting:'Inhibiendo el receptor',switching:'Cambiando el láser saliente',
 syncing:'Sincronizando el receptor',stabilizing:'Estabilizando el receptor',
 completed:'Láser y receptor confirmados',failed:'Coordinación fallida',
};
const coordinationReasons={
 incompatible:'Firmware incompatible',offline:'Sin conexión',timeout:'Tiempo de espera agotado',
 rejected:'Orden rechazada',expired:'Orden vencida',uncertain:'Confirmación incierta',
 sync_failed:'Receptor sin confirmar',
};

function matchingLaserCoordination(report,command,receiver,now){
 return Boolean(command&&report?.commandId===command.id&&report.receiverNode===receiver&&
  LASER_COORDINATION_STATES.includes(report.state)&&LASER_COORDINATION_REASONS.includes(report.reason)&&
  typeof report.ts==='number'&&freshTime(report.ts,now)&&
  (!Number.isFinite(command.time)||report.ts>=command.time));
}

export const laserCommandPending=(command,now=Date.now())=>
 ['pending','acknowledged'].includes(command?.status)&&
 (!Number.isFinite(command.time)||now-command.time<=LASER_COMMAND_WINDOW);

export function laserCoordinationLabel(report,command,receiver,now=Date.now()){
 if(!command)return null;
 const pending=['pending','acknowledged'].includes(command.status);
 if(pending&&Number.isFinite(command.time)&&now-command.time>LASER_COMMAND_WINDOW)return 'Orden vencida · Resultado sin confirmar';
 if(!matchingLaserCoordination(report,command,receiver,now))return pending?'Esperando coordinación de Base A':null;
 if(report.state==='completed'&&!laserCoordinationConfirmed(report,command,receiver,now))return 'Esperando confirmación final de Base A';
 return coordinationLabels[report.state]+(coordinationReasons[report.reason]?' · '+coordinationReasons[report.reason]:'');
}

export function laserCoordinationConfirmed(report,command,receiver,now=Date.now()){
 return matchingLaserCoordination(report,command,receiver,now)&&
  command.status==='completed'&&report.state==='completed'&&report.reason==='none';
}
