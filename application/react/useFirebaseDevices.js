import {useEffect,useState} from 'react';
import {onAuthStateChanged} from 'firebase/auth';
import {onValue,ref} from 'firebase/database';
import {auth,db} from './firebase';
import {devices} from './data';
import {collectDetectedUids,loadDetectedUids,saveDetectedUids,loadNfcPresentations,rememberNfcPresentations,pendingDetectedUids} from './detectedNfc';
import {telemetryFor} from './deviceTelemetry';
export function firebaseError(error){
 const code=error.code||'';
 if(code.toLowerCase().includes('permission_denied'))return 'Las reglas actuales no permiten leer /devices con esta cuenta. No se modificaron los permisos.';
 const messages={'auth/invalid-credential':'Correo o contraseña incorrectos.','auth/invalid-email':'Revisa el formato del correo.','auth/user-disabled':'Esta cuenta está deshabilitada.','auth/too-many-requests':'Demasiados intentos. Intenta más tarde.','auth/network-request-failed':'No fue posible conectar. Revisa tu conexión.','auth/operation-not-allowed':'El acceso por correo y contraseña no está habilitado.'};
 return messages[code]||`No se pudo completar la operación (${code||'error desconocido'}).`;
}
export function useFirebaseDevices(){
 const [session,setSession]=useState({user:null,ready:false}),[reading,setReading]=useState({owner:null,data:null,phase:'loading',linked:false,offset:0,error:'',modules:{}}),[authError,setAuthError]=useState(''),[now,setNow]=useState(Date.now);
 useEffect(()=>onAuthStateChanged(auth,user=>{setSession({user,ready:true});setAuthError('')},error=>{setSession({user:null,ready:true});setAuthError(firebaseError(error))}),[]);
 const uid=session.user?.uid;
 useEffect(()=>{
  if(!uid){setReading({owner:null,data:null,phase:'loading',linked:false,offset:0,error:'',modules:{}});return}
  let active=true;
  let offset=0;
  let detectedUids=loadDetectedUids(uid);
  let presentations=loadNfcPresentations(uid);
  let registeredTags=null;
  setReading({owner:uid,data:null,phase:'loading',linked:false,offset:0,error:'',modules:{},detectedUids});
  const update=patch=>{if(active)setReading(s=>({...s,...patch}))};
  function receive(path,snapshot){
   if(!active)return;
   const data=snapshot.val();
   const modules={data,phase:'ready',error:''};
   if(path==='nfcTags')registeredTags=data;
   let observed=detectedUids;
   if(path==='devices'){
    // Observe the presentation before React batches a following card removal.
    const receivedAt=Date.now()+offset;
    observed=collectDetectedUids(detectedUids,data,receivedAt,presentations);
    presentations=rememberNfcPresentations(uid,presentations,data,receivedAt);
   }
   const pending=pendingDetectedUids(observed,registeredTags);
   if(pending!==detectedUids){
    detectedUids=pending;
    saveDetectedUids(uid,pending);
   }
   setReading(s=>({...s,...(path==='devices'?{data,phase:'ready',error:''}:{}),
    detectedUids:pending,modules:{...s.modules,[path]:modules}}));
  }
  const paths={
   ...Object.fromEntries(['devices','personnel','nfcTags','detections','events','commands'].map(path=>[path,path])),
   notificationSystem:'notificationSystem/public',
   notificationReads:`notificationReads/${uid}`,
  };
  const unsubscribers=[
   ...Object.entries(paths).map(([key,path])=>onValue(ref(db,path),snap=>receive(key,snap),error=>{
    if(!active)return;
    setReading(s=>({...s,...(key==='devices'?{data:null,phase:'error',error:firebaseError(error)}:{}),
     modules:{...s.modules,[key]:{data:null,phase:'error',error:`Lectura de /${path} denegada o no disponible (${error.code||'error'}).`}}}));
   })),
   onValue(ref(db,'.info/connected'),snap=>update({linked:snap.val()===true}),()=>update({linked:false})),
   onValue(ref(db,'.info/serverTimeOffset'),snap=>{offset=Number.isFinite(snap.val())?snap.val():0;update({offset})},()=>{offset=0;update({offset})}),
  ];
  const timer=setInterval(()=>setNow(Date.now()),1000);
  const refresh=()=>setNow(Date.now());
  document.addEventListener('visibilitychange',refresh);window.addEventListener('focus',refresh);
  return()=>{active=false;unsubscribers.forEach(unsubscribe=>unsubscribe());clearInterval(timer);document.removeEventListener('visibilitychange',refresh);window.removeEventListener('focus',refresh)};
 },[uid]);
 const current=reading.owner===uid&&!!uid?reading:{data:null,phase:'loading',linked:false,offset:0,error:'',modules:{}};
 const telemetry=Object.fromEntries(devices.map(d=>[d.id,telemetryFor(d.id,current.data,{now:now+current.offset,user:!!uid,phase:current.phase,linked:current.linked})]));
 const status=!session.ready?'Comprobando sesión…':!uid?'Inicia sesión en Configuración para consultar los equipos.':current.error?current.error:!current.linked?'Conectando con Firebase…':current.phase==='ready'?'Firebase · Lectura en tiempo real':'Esperando lectura de /devices…';
 return {...session,telemetry,status,now:Date.now()+current.offset,rawDevices:current.data,detectedUids:current.detectedUids??[],modules:current.modules||{},error:current.error||authError,phase:current.phase,linked:current.linked};
}
