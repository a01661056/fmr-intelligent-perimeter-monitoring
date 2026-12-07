import {get,push,ref,runTransaction,serverTimestamp,set,update,onValue} from 'firebase/database';
import {normalizeUid,displayUid,canSendCommand,entries} from './realModels.js';
import {canManage,canRequest} from './accessPolicy.js';
import {BASE_ACTIONS} from './baseProtocol.js';
import {laserAction} from './beamTopology.js';
import {laserControlBlock} from './deviceTelemetry.js';
import {V7_COMMANDS} from './firmwareSupport.js';
import {MANUAL_NODE_ACTIONS,effectiveNodeState,manualNodeReady,manualNeedsQuiet,notificationOwnsNode} from './manualNodeControls.js';
export function createOperations(db,getContext,supported=V7_COMMANDS){
 const baseWrites=new Set();
 function context(admin=false){const c=getContext();if(c.mode!=='real'||!c.user||!c.linked)throw Error('Requiere Modo Real, una sesión y conexión con Firebase.');if(admin&&!canManage(c.user.uid))throw Error('Esta cuenta solo puede consultar Personal y NFC.');return {...c,canRequest:canRequest(c.user.uid)}}
 async function transact(location,callback,options){
  const stop=onValue(location,()=>{},()=>{});
  try{await get(location);return await runTransaction(location,callback,options)}finally{stop()}
 }
 function validId(id){if(typeof id!=='string'||!id||/[.#$\[\]\/]/.test(id)||id.startsWith('_'))throw Error('Identificador de registro no válido.');return id}
 async function checkPerson(personId){
  validId(personId);
  if(!(await get(ref(db,`personnel/${personId}`))).exists())throw Error('La persona ya no existe.');
 }
 function profilePayload(p){if(!p.name?.trim()||p.name.trim().length>60)throw Error('Escribe un nombre de hasta 60 caracteres.');if(!['Supervisor','Ingeniero','Técnico','Visitante'].includes(p.role))throw Error('Puesto no válido.');return {name:p.name.trim(),role:p.role,allowed:p.allowed===true,updatedAt:serverTimestamp()}}
 function waitForNotificationReceipt(uid,key){
   return new Promise((resolve,reject)=>{
    let stop=()=>{};
    const timeout=setTimeout(()=>{
     stop();
     reject(Error('La solicitud se guardó, pero el motor aún no confirma. Consulta el estado antes de repetirla.'));
    },12_000);
    stop=onValue(ref(db,`notificationSystem/receipts/${uid}/${key}`),snapshot=>{
     const receipt=snapshot.val();
     if(!receipt)return;
     clearTimeout(timeout);
     stop();
     if(receipt.status==='accepted')resolve(key);
     else reject(Error(receipt.message||'El motor rechazó la solicitud.'));
    },error=>{clearTimeout(timeout);stop();reject(error)});
   });
 }
 async function submitNotifications(payloads){
  const c=context();
  if(!c.canRequest)throw Error('La cuenta no tiene permiso para operar las notificaciones.');
  if(!payloads.length)return [];
  const requests=ref(db,`notificationSystem/requests/${c.user.uid}`);
  const entries=payloads.map(payload=>[push(requests).key,{...payload,createdAt:serverTimestamp()}]);
  await update(requests,Object.fromEntries(entries));
  return Promise.all(entries.map(([key])=>waitForNotificationReceipt(c.user.uid,key)));
 }
 return {
  async saveProfile(id,draft,expectedVersion){
   context(true);const payload=profilePayload(draft);
   if(!id){const location=push(ref(db,'personnel'));await set(location,{...payload,id:location.key,createdAt:serverTimestamp()});return location.key}
   validId(id);const result=await transact(ref(db,`personnel/${id}`),current=>{
    if(!current||(current.updatedAt??null)!==(expectedVersion??null))return;
    return {...current,...payload,id};
   },{applyLocally:false});
   if(!result.committed)throw Error('El perfil cambió o fue eliminado desde otro cliente. Cierra y vuelve a abrir la ficha.');return id;
  },
  async deleteProfile(id){
   context(true);validId(id);
   await set(ref(db,`personnel/${id}`),null);
   try{await transact(ref(db,'nfcTags'),tags=>{
    if(!tags)return tags;
    const next={...tags};
    for(const [key,tag] of entries(tags))if(tag.personId===id)next[key]={...tag,personId:null,updatedAt:serverTimestamp()};
    return next;
   },{applyLocally:false})}catch{throw Error('Perfil eliminado. No se pudieron liberar todos los vínculos; revisa NFC huérfanos.');}
  },
  async registerTag(uid){
   context(true);const key=normalizeUid(uid);
   const existing=(await get(ref(db,'nfcTags'))).val();
   for(const [oldKey,tag] of entries(existing)){
    let oldUid;try{oldUid=normalizeUid(typeof tag.uid==='string'?tag.uid:oldKey)}catch{continue}
    if(oldUid===key)throw Error('Este UID ya está registrado.');
   }
   context(true);
   const result=await transact(ref(db,`nfcTags/${key}`),current=>current===null?{uid:displayUid(key),personId:null,createdAt:serverTimestamp(),updatedAt:serverTimestamp()}:undefined,{applyLocally:false});
   if(!result.committed)throw Error('Este UID ya está registrado (posible alta desde otro cliente).');return key;
  },
  async syncDetectedTags(uids){
   context(true);
   const detected=[...new Set(uids.map(normalizeUid))];
   const existing=(await get(ref(db,'nfcTags'))).val();
   const known=new Set(entries(existing).flatMap(([key,tag])=>{
    try{return [normalizeUid(tag.uid??key)]}catch{return []}
   }));
   for(const key of detected){
    if(known.has(key))continue;
    context(true);
    await transact(ref(db,`nfcTags/${key}`),current=>current===null?{
     uid:displayUid(key),createdAt:serverTimestamp(),updatedAt:serverTimestamp(),
    }:undefined,{applyLocally:false});
   }
  },
  async deleteUnlinkedTag(key){
   context(true);
   validId(key);
   const result=await transact(ref(db,`nfcTags/${key}`),tag=>tag&&!tag.personId?null:undefined,{applyLocally:false});
   if(!result.committed)throw Error('La tarjeta ya no está disponible para borrar o ya fue vinculada.');
  },
  async linkTag(key,personId){
   context(true);validId(key);if(personId!==null)await checkPerson(personId);
   context(true);const result=await transact(ref(db,`nfcTags/${key}`),tag=>tag?{...tag,personId,updatedAt:serverTimestamp()}:undefined,{applyLocally:false});
   if(!result.committed)throw Error('La tarjeta ya no existe.');
   // Concurrent deletes can still race across roots under the existing rules.
   // The UI explicitly marks orphan links and never authorizes them.
  },
  async linkDetectedTag(uid,personId){
   context(true);
   const canonical=normalizeUid(uid);
   await checkPerson(personId);
   const existing=(await get(ref(db,'nfcTags'))).val();
   const matches=entries(existing).filter(([key,tag])=>{
    try{return normalizeUid(tag.uid??key)===canonical}
    catch{return false}
   });
   if(matches.length>1)throw Error('Este UID tiene varios registros en Firebase.');
   const key=matches[0]?.[0]??canonical;
   validId(key);
   context(true);
   const result=await transact(ref(db,`nfcTags/${key}`),tag=>{
    if(tag?.personId&&tag.personId!==personId)return;
    if(!tag&&matches.length)return;
    return {
     ...(tag??{uid:displayUid(canonical),createdAt:serverTimestamp()}),
     personId,updatedAt:serverTimestamp(),
    };
   },{applyLocally:false});
   if(!result.committed)throw Error('La tarjeta cambió desde otro cliente. Revisa los vínculos y vuelve a intentar.');
  },
  async submitNotification(payload){
   const [key]=await submitNotifications([payload]);
   return key;
  },
  submitNotifications,
  async markNotificationRead(id){
   const c=context();
   validId(id);
   await set(ref(db,`notificationReads/${c.user.uid}/${id}`),true);
  },
  async markNotificationsRead(ids){
   const c=context();
   if(!ids.length)return;
   const flags=Object.fromEntries(ids.map(id=>[validId(id),true]));
   await update(ref(db,`notificationReads/${c.user.uid}`),flags);
  },
  async requestCommand(device,action){
   const c=context();if(!canSendCommand(c,device,action,supported))throw Error('Acción física no habilitada: falta soporte confirmado del firmware o permiso.');
   const coordinatedLaser=supported===V7_COMMANDS&&laserAction(action);
   const laserBlock=coordinatedLaser?laserControlBlock(c.devices,device,c.now):null;
   if(laserBlock)throw Error(laserBlock);
   if(MANUAL_NODE_ACTIONS.some(option=>option.action===action)){
    if(!manualNodeReady(c.devices,device,c.now))throw Error('Base A y el nodo deben anunciar controles manuales V7 y estar conectados.');
    const effective=effectiveNodeState(c.devices[device],c.now);
    if(!effective)throw Error('El nodo requiere un reporte efectivo vigente.');
    if(manualNeedsQuiet(action)&&notificationOwnsNode(effective,c.delivery?.[device]))throw Error('Una notificación tiene prioridad sobre el sonido.');
   }
   const kind=BASE_ACTIONS.find(candidate=>candidate.action===action)?.kind;
   const key=kind&&device.startsWith('base')?device+'/'+kind:null;
   if(key&&baseWrites.has(key))throw Error('Ya hay una solicitud en curso para este sensor.');
   if(key)baseWrites.add(key);
   try{
    const location=push(ref(db,'commands'));
    await set(location,{device,action,requestedBy:c.user.uid,status:'pending',createdAt:serverTimestamp()});
    return location.key;
   }finally{if(key)baseWrites.delete(key)}

  }
 };
}
