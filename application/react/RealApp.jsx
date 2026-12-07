import { useDetectedNfcSync } from './useDetectedNfcSync';
import { useBaseMonitoring } from './useBaseMonitoring';
import { BASE_STATE_LABELS } from './baseTelemetry';
import { EDITABLE_TRACKING, loadTracking, normalizeTracking } from './trackingConfig';
import TrackingSettings from './TrackingSettings';
import './bases.css';
import {SessionUser} from './SessionGate';
import {useCommandFeedback} from './useCommandFeedback';
import React,{useMemo,useRef,useState} from 'react';
import {Map,Cpu,Users,Radio,Bell,Settings,Menu,X,UserRound,ShieldCheck,Wrench,LogOut} from 'lucide-react';
import {devices,colors} from './data';
import {LaserLogo} from './common';
import MapView from './MapView';
import Devices from './Devices';
import FirebaseSession from './FirebaseSession';
import {AppearanceSettings} from './Appearance';
import {signOut} from 'firebase/auth';
import {auth,db} from './firebase';
import {firebaseError} from './useFirebaseDevices';
import {createOperations} from './firebaseOperations';
import {accountPermission,canManage,canRequest,TECH_UID} from './accessPolicy';
import {personnelFrom,tagsFrom,detectionsFrom,eventsFrom,commandsFrom} from './realModels';
import {effectiveAccess} from './notificationCatalog';
import {effectiveNodeState,MANUAL_PATTERNS} from './manualNodeControls';
import {NotificationControl,NotificationHistory} from './NotificationCenter';
import {legacyHistoryItems,sharedTargets,rankedActiveIncidents} from './notificationModels';
import {incidentFromSearch} from './notificationLinks';
import {DEVICE_KEYS,incomingBeamReading,laserControlBlock,laserCommandPending} from './deviceTelemetry';
import {RealPersonnel,RealNfc,CommandsPanel,ModuleStatus} from './RealPanels';
const sections=[[Map,'Mapa'],[Cpu,'Dispositivos'],[Users,'Personas'],[Radio,'Vincular'],[Bell,'Notificaciones']];
const drawerSections=[...sections,[Settings,'Configuración']];
import {laserAction} from './beamTopology';
const empty={};
const mapPreferencesKey='fmr-v7-map-visuals';
function loadMapPreferences(){
 try{return JSON.parse(localStorage.getItem(mapPreferencesKey))??{};}catch{return {};}
}
function incidentLink(){
 if(typeof window==='undefined')return null;
 return incidentFromSearch(window.location.search);
}
export default function RealApp({live,getContext}){
 const [focusIncident,setFocusIncident]=useState(incidentLink);
 const [tab,setTab]=useState(()=>focusIncident?'Eventos':'Mapa'),[group,setGroup]=useState(null),[nodeId,setNodeId]=useState('n1'),[baseId,setBaseId]=useState('a'),[mapMode,setMapMode]=useState('technical'),[card,setCard]=useState(null),[highlight,setHighlight]=useState(null),[detected,setDetected]=useState(false),[personFocus,setPersonFocus]=useState(null);
 const [mapPreferences,setMapPreferences]=useState(loadMapPreferences);
 const [laserRequests,setLaserRequests]=useState({});
 const [laserError,setLaserError]=useState('');
 const laserInFlight=useRef(new Set());
 const drawer=useRef(null);
 const showLos=mapPreferences.showLos!==false,numbered=mapPreferences.numbered!==false;
 function toggleVisual(key){
  const next={...mapPreferences,[key]:mapPreferences[key]===false};
  setMapPreferences(next);
  try{localStorage.setItem(mapPreferencesKey,JSON.stringify(next));}catch{/* Session fallback */}
 }
 const [drawerOpen,setDrawerOpen]=useState(false);
 const [signingOut,setSigningOut]=useState(false);
 const [logoutError,setLogoutError]=useState('');
 async function logout(){
  if(signingOut)return;
  setSigningOut(true);
  setLogoutError('');
  try{await signOut(auth)}
  catch(error){setLogoutError(firebaseError(error))}
  finally{setSigningOut(false)}
 }
 function openDrawer(){
  if(!drawer.current||drawer.current.open)return;
  drawer.current.showModal();
  setDrawerOpen(true);
  setDetected(false);
 }
 const operations=useMemo(()=>createOperations(db,getContext),[getContext]);
 const [localTracking,setLocalTracking]=useState(loadTracking);
 const system=live.modules.notificationSystem?.data??empty;
 const readFlags=live.modules.notificationReads?.data??empty;
 const read=useMemo(()=>Object.fromEntries(Object.entries(readFlags)
  .map(([id,value])=>[id.replace(/^_cleared_/,''),value])),[readFlags]);
 const ready=live.linked&&Number.isFinite(system.heartbeatAt)&&Math.abs(live.now-system.heartbeatAt)<=10_000;
 const sharedCalibration=system.calibration;
 const trackingConfig=useMemo(()=>sharedCalibration?normalizeTracking(sharedCalibration.settings):localTracking,[sharedCalibration,localTracking]);
 const profiles=useMemo(()=>personnelFrom(live.modules.personnel?.data),[live.modules.personnel?.data]);
 const tags=useMemo(()=>tagsFrom(live.modules.nfcTags?.data,profiles),[live.modules.nfcTags?.data,profiles]);
 const commands=useMemo(()=>commandsFrom(live.modules.commands?.data),[live.modules.commands?.data]);
 const detectionData=detectionsFrom(live.modules.detections?.data,profiles,live.now);
 const {bases,people:trackedPeople,soundEvents,hasRadarContract}=useBaseMonitoring(live,trackingConfig,profiles,tags);
 const fallback=hasRadarContract?trackedPeople:live.linked?detectionData.active:[];
 const people=ready&&sharedCalibration?sharedTargets(system.targets,profiles,live.now,trackingConfig.trackAge,system.mode?.value):
  fallback.map(person=>({...person,authorized:effectiveAccess(person,system.mode?.value)}));
 const recordedEvents=eventsFrom(live.modules.events?.data).filter(event=>event.kind!=='beam_break');
 const events=legacyHistoryItems(system.incidents,recordedEvents,soundEvents,system.categories);
 const activeIncidents=rankedActiveIncidents(system.incidents);
 const resolveIncident=incidentId=>operations.submitNotification({action:'resolve',incidentId});
 const feedback=useCommandFeedback(commands,live,bases);
 const equipment=devices.map(d=>d.id==='a'||d.id==='b'?{...d,...trackingConfig.poses['base'+d.short]}:d);
 async function saveTracking(config){
  if(ready&&editable){
   const settings={poses:config.poses,...Object.fromEntries(EDITABLE_TRACKING.map(([key])=>[key,config[key]]))};
   await operations.submitNotification({action:'calibration',settings});
   setCard(null);
   return 'Calibración compartida guardada.';
  }
  setLocalTracking(config);
  setCard(null);
  localStorage.setItem('fmr-v7-tracking',JSON.stringify(config));
  return 'Guardada en este navegador.';
 }
 const editable=canManage(live.user?.uid),requestable=canRequest(live.user?.uid),timer=useRef(null);
 const AccountIcon=editable?ShieldCheck:live.user?.uid===TECH_UID?Wrench:UserRound;
 const nfcSyncError=useDetectedNfcSync(live,tags,operations,editable);
 React.useEffect(()=>()=>clearTimeout(timer.current),[]);
 const hardware=Object.fromEntries(devices.map(d=>{
  const raw=DEVICE_KEYS[d.id].map(key=>live.rawDevices?.[key]).find(value=>value&&typeof value==='object')||{};
  const t=live.telemetry[d.id];
  const state=d.id==='b'?(bases.baseB.ble==='online'?'online':'offline'):t.state;
  const target='nodo'+d.short;
  const latestLaser=commands.find(command=>command.device===target&&laserAction(command.action));
  const awaitingReadback=laserRequests[target]&&live.now-laserRequests[target].time<30_000&&
   !commands.some(command=>command.id===laserRequests[target].id);
  const laserAvailable=d.id.startsWith('n')&&requestable&&live.linked&&live.modules.commands?.phase==='ready'&&
   !awaitingReadback&&!laserInFlight.current.has(target)&&!laserCommandPending(latestLaser,live.now)&&
   !laserControlBlock(live.rawDevices,target,live.now);
  const effective=effectiveNodeState(raw,live.now);
  const ledColor=effective?MANUAL_PATTERNS.find(category=>category.pattern===effective.led)?.color:
   raw.capabilities?.manualActuatorsV7===true?undefined:colors.find(color=>color.id===raw.led)?.hex;
  return [d.id,{
   connected:state==='online',
   statusLabel:d.id==='b'?BASE_STATE_LABELS[state]:t.label,
   statusTone:state==='online'?'positive':state==='offline'?'negative':'neutral',
   laser:raw.laser===true,laserKnown:typeof raw.laser==='boolean',laserAvailable,
   incomingBeam:d.id.startsWith('n')?incomingBeamReading(live.linked?live.rawDevices:null,'nodo'+d.short,live.now):null,ledColor,
  }];
 }));
 const connectedCount=devices.filter(device=>hardware[device.id].connected).length;
 const activeAudio=soundEvents.filter(e=>e.liveAlert&&system.categories?.acoustic_event?.enabled!==false).map(e=>e.source==='baseA'?'a':'b');
 async function toggleLaser(device){
  const target='nodo'+device.short;
  if(!hardware[device.id].laserAvailable||laserInFlight.current.has(target))return;
  laserInFlight.current.add(target);
  setLaserRequests(previous=>({...previous,[target]:{time:live.now}}));
  setLaserError('');
  try{
   const id=await operations.requestCommand(target,hardware[device.id].laser?'laser_off':'laser_on');
   setLaserRequests(previous=>({...previous,[target]:{id,time:live.now}}));
  }catch(error){
   setLaserRequests(previous=>({...previous,[target]:null}));
   setLaserError(firebaseError(error));
  }finally{laserInFlight.current.delete(target);}
 }
 const canMarkRead=live.modules.notificationReads?.phase==='ready';
 const unread=canMarkRead?events.filter(event=>!read[event.id]).length:0;
 function navigate(next){setTab(next);setCard(null);setDetected(false);setFocusIncident(null);window.scrollTo({top:0,behavior:'instant'})}
 function locate(d){navigate('Mapa');clearTimeout(timer.current);setHighlight(d.id);timer.current=setTimeout(()=>setHighlight(null),3600)}
 function controls(d){setGroup(d.id.startsWith('n')?'nodos':'bases');d.id.startsWith('n')?setNodeId(d.id):setBaseId(d.id);navigate('Dispositivos')}
 const summary=!live.linked?'Sin enlace con Firebase':!hasRadarContract?live.modules.detections?.error:null;

 return <div className="app">
 <header className="topbar">
  <div className="header-brand">
   <button type="button" className="header-icon drawer-trigger" aria-label="Abrir menú" aria-haspopup="dialog"
    aria-controls="app-drawer" aria-expanded={drawerOpen} onClick={openDrawer}><Menu size={22}/></button>
   <a className="brand" href="#" onClick={e=>{e.preventDefault();navigate('Mapa')}}>
    <LaserLogo size={32}/><strong>FMR<span>Monitoring</span></strong>
   </a>
  </div>
  <div className="header-actions">
   <button className="people-counter" aria-label="Ver personas detectadas" aria-expanded={detected} onClick={()=>setDetected(!detected)}><Users size={16}/>{people.length}</button>
   <button className={`header-icon header-notifications ${tab==='Eventos'?'active':''}`} aria-current={tab==='Eventos'?'page':undefined} aria-label={`Historial de notificaciones, ${unread} no leídas`} onClick={()=>navigate('Eventos')}><Bell size={21}/>{unread>0&&<i className="notification-badge">{unread}</i>}</button>
   <span className="header-account">
    <SessionUser user={live.user}/>
    <AccountIcon size={17} role="img" aria-label={accountPermission(live.user?.uid)}/>
   </span>
  </div>
  {detected&&<aside className="real-detected-menu" role="dialog" aria-label="Personas detectadas">{people.length?people.map(p=><button key={p.id} onClick={()=>{setPersonFocus(p.profileId);navigate(p.profileId?'Personas':'Vincular')}}>{p.targetId} · {p.label}<br/>{p.identified?(p.authorized?'Con acceso':'Sin acceso'):'Identidad no confirmada'}</button>):<p>Sin personas detectadas.</p>}</aside>}
 </header>
 <dialog id="app-drawer" ref={drawer} className="app-drawer" aria-label="Menú lateral"
  onClose={()=>setDrawerOpen(false)} onClick={event=>{if(event.target===event.currentTarget)drawer.current.close()}}>
  <div className="drawer-content">
   <div className="drawer-header">
    <span className="drawer-avatar"><AccountIcon size={21} aria-hidden="true"/></span>
    <SessionUser user={live.user}/>
    <button type="button" className="drawer-close" aria-label="Cerrar menú" onClick={()=>drawer.current.close()}><X size={22} aria-hidden="true"/></button>
   </div>
   <nav className="drawer-nav" aria-label="Secciones">
    {drawerSections.map(([Icon,name])=><button type="button" key={name} aria-current={tab===name?'page':undefined}
     onClick={()=>{drawer.current.close();navigate(name)}}><Icon size={21} aria-hidden="true"/><span>{name}</span></button>)}
   </nav>
   <footer className="drawer-footer">
    {logoutError&&<p className="negative" role="alert">{logoutError}</p>}
    <button type="button" className="drawer-logout" onClick={logout} disabled={signingOut}>
     <LogOut size={20} aria-hidden="true"/>{signingOut?'Cerrando sesión…':'Cerrar sesión'}
    </button>
   </footer>
  </div>
 </dialog>
 <main className={tab==='Mapa'?'map-page':'section-page'}>{!['Mapa','Personas'].includes(tab)&&<div className={tab==='Dispositivos'?'section-heading device-section-heading':'section-heading'}>
  <h1>{tab==='Eventos'?'Historial de notificaciones':tab}</h1>
  {tab==='Dispositivos'&&<span className="device-count" role="status" aria-label="Equipos conectados">{connectedCount}/{devices.length}</span>}
 </div>}
 {tab==='Mapa'&&<MapView {...{people,hardware,highlight,card,setCard,showLos,numbered,summary,activeIncidents,resolveIncident,laserError}}
   mode={mapMode} setMode={setMapMode} onInspect={setCard} onControls={controls} onToggle={toggleLaser}
   onLosChange={()=>toggleVisual('showLos')} onNumberedChange={()=>toggleVisual('numbered')}
   canResolve={requestable&&ready} equipment={equipment} activeAudio={activeAudio}/>}
 {tab==='Dispositivos'&&<Devices live={live} bases={bases} {...{group,setGroup,nodeId,setNodeId,baseId,setBaseId}} onLocate={locate} renderCommands={d=><CommandsPanel key={d.id} device={d} details={bases['base'+d.short]} {...{commands,live,operations,feedback}} canRequest={requestable} notificationSystem={system} notificationReady={ready}/>}/>}
 {tab==='Personas'&&<RealPersonnel {...{live,profiles,editable,operations}} focusId={personFocus}/>}
 {tab==='Vincular'&&<RealNfc {...{live,profiles,tags,bases,editable,operations}} syncError={nfcSyncError}/>}
 {tab==='Eventos'&&<>
  <ModuleStatus live={live} name="notificationSystem"/>
  <NotificationHistory events={events} {...{read,canMarkRead}} focusId={focusIncident} markRead={operations.markNotificationRead}
   canResolve={requestable&&ready} resolveIncident={resolveIncident}
   clearHistory={async unreadIds=>{
    if(activeIncidents.length)await operations.submitNotification({action:'resolve_all',confirmed:true});
    await operations.markNotificationsRead(unreadIds);
   }}
   hasActiveIncidents={activeIncidents.length>0} canClearHistory={requestable&&live.linked&&(activeIncidents.length>0?ready:canMarkRead)}/>
 </>}
 {tab==='Notificaciones'&&<NotificationControl {...{system,ready}} canRequest={requestable} submit={operations.submitNotification} submitBatch={operations.submitNotifications}/>}
 {tab==='Configuración'&&<><FirebaseSession live={live} motorReady={ready}/><AppearanceSettings/><TrackingSettings revision={sharedCalibration?.revision??0} config={trackingConfig} onSave={saveTracking} shared={Boolean(sharedCalibration)} writable={!sharedCalibration||ready&&editable}/></>}
 </main><nav className="bottom-nav" aria-label="Navegación principal">{sections.map(([Icon,name])=><button key={name} className={tab===name?'active':''} aria-current={tab===name?'page':undefined} aria-label={name} title={name} onClick={()=>navigate(name)}><span><Icon size={23} aria-hidden="true"/></span></button>)}</nav></div>;
}
