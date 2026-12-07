import { randomUUID } from 'node:crypto';
import { createServer } from 'node:http';
import { applicationDefault, initializeApp, deleteApp } from 'firebase-admin/app';
import { getDatabase, ServerValue } from 'firebase-admin/database';
import { stepNotifications } from './notificationEngine.js';
import { BEAM_LASER_OFF } from './beamIncidents.js';

const emulator = process.env.FIREBASE_DATABASE_EMULATOR_HOST;
const projectId = process.env.FMR_ENGINE_PROJECT;
const databaseURL = process.env.FMR_DATABASE_URL;
if (!projectId || !databaseURL ||
    (emulator ? !projectId.startsWith('demo-') : process.env.FMR_ALLOW_PRODUCTION_ENGINE !== '1')) {
  throw Error('Indica un proyecto demo-* y un emulador. Un entorno real requiere FMR_ALLOW_PRODUCTION_ENGINE=1.');
}

if (emulator && !/^https?:\/\//.test(databaseURL)) throw Error('FMR_DATABASE_URL debe ser una URL.');
if (emulator && new URL(databaseURL).searchParams.get('ns') &&
    new URL(databaseURL).searchParams.get('ns')!==projectId) throw Error('El namespace del emulador debe coincidir con el proyecto.');

const credential=emulator?null:applicationDefault();
if(credential){
  try { await credential.getAccessToken(); }
  catch { throw Error('No se pudo autorizar Google. Usa el menú Motor V7 → Autorizar Google.'); }
}
const app = initializeApp({ projectId, databaseURL, ...(credential ? {credential} : {}) });
const db = getDatabase(app);
const owner = randomUUID();
const root = db.ref('notificationSystem');
const hardwareEnabled = process.env.FMR_ENABLE_V7_HARDWARE === '1';
const recalibrationEnabled = hardwareEnabled || process.env.FMR_ENABLE_V7_MIC_RECALIBRATION === '1';
const inputs = {};
const sourcePaths=['devices','personnel','nfcTags','events','commands'];
let running=false, stopped=false, offset=0, linked=false, leaseUntil=0, heartbeatAt=0;
const listeners=sourcePaths.map(path=>{
  const ref=db.ref(path);
  const cb=ref.on('value',snap=>{inputs[path]=snap.val()});
  return ()=>ref.off('value',cb);
});
const serverOffset=db.ref('.info/serverTimeOffset');
const offsetListener=serverOffset.on('value', snap=>{offset=Number(snap.val())||0;});
listeners.push(()=>serverOffset.off('value',offsetListener));

const connection=db.ref('.info/connected');
const connectionListener=connection.on('value',snap=>{linked=snap.val()===true;});
listeners.push(()=>connection.off('value',connectionListener));

function healthy(now){
  return !stopped&&linked&&leaseUntil>now&&heartbeatAt>0&&Math.abs(now-heartbeatAt)<=10_000;
}

// RTDB omits nulls and empty containers, and may return dense arrays as objects.
function canonical(value) {
  if(!value||typeof value!=='object')return value??null;
  const fields=Object.entries(value).sort(([a],[b])=>a.localeCompare(b))
    .map(([key,child])=>[key,canonical(child)]).filter(([,child])=>child!==null);
  return fields.length?Object.fromEntries(fields):null;
}

try { await root.get(); }
catch {
  listeners.forEach(unsubscribe=>unsubscribe());
  await deleteApp(app);
  throw Error('Firebase rechazó el acceso del motor. Revisa la autorización de Google y los permisos para el proyecto FMR.');
}

async function tick() {
  if(running||stopped||!linked||!sourcePaths.every(path=>Object.hasOwn(inputs,path)))return;
  running=true;
  try {
    const now=Date.now()+offset;
    const snapshot={...inputs};
    const claim=await root.transaction(current=>{
      if(current?.lease?.owner!==owner&&current?.lease?.until>now)return;
      const next=stepNotifications(current,snapshot,{now,hardwareEnabled,recalibrationEnabled});
      const lease=current?.lease?.owner===owner&&current.lease.until-now>8000?current.lease:{owner,until:now+12_000};
      next.lease=lease;
      next.public.heartbeatAt=current?.public?.heartbeatAt&&now-current.public.heartbeatAt<3000
        ?current.public.heartbeatAt:now;
      if(JSON.stringify(canonical(current))===JSON.stringify(canonical(next)))return;
      return next;
    },undefined,false);
    const state=claim.snapshot.val();
    leaseUntil=state?.lease?.owner===owner?state.lease.until:0;
    heartbeatAt=state?.public?.heartbeatAt??0;
    if(!healthy(Date.now()+offset)||!recalibrationEnabled)return;
    for(const [id,order] of Object.entries(state.runtime?.outbox??{})){
      if(!hardwareEnabled&&order.action!=='mic_recalibrate')continue;
      const sentAt=Date.now()+offset;
      const node=state.runtime.nodes?.[order.device];
      const base=state.public.capabilities?.[order.device];
      if(order.expiresAt<=sentAt||state.lease.until<=sentAt)continue;
      if(order.action==='alert_pattern'&&(node?.commandId!==id||node.readiness!=='ready'))continue;
      if(order.action==='mic_recalibrate'&&(!base?.online||!base.supported||
        state.public.recalibration[order.device]?.commandId!==id||state.public.recalibration[order.device].state!=='pending'))continue;
      if(order.action==='beam_alert_resolve'){
        const incident=state.public.incidents[order.incidentId]??state.runtime.suppressedBeams?.[order.incidentId];
        const resolution=incident?.beamDelivery;
        if(resolution?.commandId!==id||resolution.state!=='pending'||!state.runtime.beamConfig?.[order.device]?.ready)continue;
      }
      if(order.action==='beam_alert_enable'||order.action==='beam_alert_disable'){
        const config=state.runtime.beamConfig?.[order.device];
        if(!config?.ready||config.commandId!==id)continue;
      }
      const age=Math.max(0,sentAt-order.createdAt);
      const remaining=ms=>ms>0?Math.max(0,Math.round(ms-age)):ms;
      const payload={...order,createdAt:ServerValue.TIMESTAMP};
      if(order.action==='alert_pattern'){
        payload.soundRemainingMs=remaining(order.soundRemainingMs);
        payload.ledRemainingMs=remaining(order.ledRemainingMs);
        payload.playSound=order.playSound&&payload.soundRemainingMs!==0;
        if(order.pattern!=='00'&&payload.ledRemainingMs===0)continue;
      }
      await db.ref('commands/'+id).transaction(existing=>existing==null?payload:undefined,undefined,false);
    }
  } catch(error) {
    leaseUntil=0;
    console.error('FMR engine:',error.code||'error al actualizar Firebase');
  } finally {running=false;}
}

const timer=setInterval(tick,300);
const health=createServer((req,res)=>{
  if(req.url!=='/health'){res.writeHead(404).end();return;}
  const leader=healthy(Date.now()+offset);
  res.writeHead(leader?200:503,{'Content-Type':'application/json','Cache-Control':'no-store'})
    .end(JSON.stringify({leader,linked,projectId,hardwareEnabled,recalibrationEnabled,beamClosure:BEAM_LASER_OFF,heartbeatAt:leader?heartbeatAt:null,pid:process.pid}));
});
health.listen(Number(process.env.PORT)||8797,process.env.FMR_HEALTH_HOST??'127.0.0.1');
console.log('FMR V7 · motor en ' + projectId + ' · actuación ' + (hardwareEnabled?'habilitada por capacidad':'desactivada'));

async function stop(){
  if(stopped)return;
  stopped=true;
  clearInterval(timer);
  listeners.forEach(unsubscribe=>unsubscribe());
  health.close();
  await deleteApp(app);
}
process.once('SIGTERM',stop);
process.once('SIGINT',stop);
