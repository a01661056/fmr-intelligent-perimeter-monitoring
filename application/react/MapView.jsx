import { beamDetectionStatus, incomingBeamLabel } from './deviceTelemetry';
import { BEAM_RECEIVER, beamNodeName } from './beamTopology';
import React,{useRef,useEffect,useId,useState}from'react';
import{X,Check,Settings,ChevronRight,Plus,Minus,RotateCcw,Bell,BellRing}from'lucide-react';
import{devices,isNode,logo,colors,fmt}from'./data';
import{RoleIcon,Toggle}from'./common';
import{useTheme}from'./Appearance';
import {CATEGORIES} from './notificationCatalog';
import {awaitingBeamResolution} from './notificationModels';
import './map-controls.css';

const MAP_UNITS_PER_METER = 43;
const MAP_ORIGIN_Y = 304;
const DEFAULT_ZOOM = 90;
const MIN_ZOOM = 50;
const MAX_ZOOM = 120;
const DEFAULT_BOTTOM_Y = -2.5;
export default function MapView({people,hardware,blocked,mode,setMode,highlight,onInspect,onToggle,card,setCard,onControls,playing,noise,showLos,numbered,readOnly=false,summary,equipment=devices,activeAudio=[],activeIncidents=[],resolveIncident,canResolve,laserError,onLosChange,onNumberedChange}){
 const stage=useRef(null),[size,setSize]=useState({width:390,height:620}),[zoom,setZoom]=useState(DEFAULT_ZOOM);
 const disclosureGroup=useId();
 const priorityIncident=activeIncidents[0];
 const AlertBell=priorityIncident?BellRing:Bell;
 useEffect(()=>{const observer=new ResizeObserver(([entry])=>setSize({width:Math.max(entry.contentRect.width,1),height:Math.max(entry.contentRect.height,1)}));observer.observe(stage.current);return()=>observer.disconnect()},[]);
 // Use the former 120% framing at 100%, and preserve the wide view at 50%.
 const cameraZoom=zoom<=100 ? .5+(zoom-50)*.7/50 : 1.2*(zoom/100);
 const defaultScale=Math.min(size.width/250,size.height/285),fullScale=Math.min(size.width/610,size.height/410),fraction=(cameraZoom-.5)/.5;
 const scale=cameraZoom<1?fullScale+(defaultScale-fullScale)*fraction:defaultScale*cameraZoom;
 const viewWidth=size.width/scale,viewHeight=size.height/scale;
 const previousTop=(cameraZoom<1?220+28*fraction:248)+MAP_UNITS_PER_METER-viewHeight/2;
 const defaultBottom=MAP_ORIGIN_Y-DEFAULT_BOTTOM_Y*MAP_UNITS_PER_METER;
 // Align the default view's bottom edge while preserving the framing at both zoom limits.
 const alignment=zoom<=DEFAULT_ZOOM?(zoom-MIN_ZOOM)/(DEFAULT_ZOOM-MIN_ZOOM):(MAX_ZOOM-zoom)/(MAX_ZOOM-DEFAULT_ZOOM);
 const top=previousTop+(defaultBottom-viewHeight-previousTop)*alignment;
 const camera={x:340-viewWidth/2,y:top,width:viewWidth,height:viewHeight,labelSize:12/scale};
 const changeZoom=value=>{setCard(null);setZoom(Math.max(MIN_ZOOM,Math.min(MAX_ZOOM,value)))};
 const inspect=(type,id,e)=>{const marker=e.currentTarget.getBoundingClientRect(),r=stage.current.getBoundingClientRect();onInspect({type,id,x:marker.x+marker.width/2-r.x,y:marker.y+marker.height/2-r.y,width:r.width,height:r.height})};
 const person=card?.type==='person'?people.find(p=>p.id===card.id):null,device=card?.type==='device'?equipment.find(d=>d.id===card.id):null;
 return <section className="full-map" aria-label="Mapa del perímetro">
  <div className="map-toolbar">
   <h1>Mapa</h1>
   <div className="map-view-control" aria-label="Vista del mapa">
    {[['technical','Técnica'],['simple','Simple']].map(([id,text])=><button key={id}
      aria-pressed={mode===id} onClick={()=>{setMode(id);setCard(null)}}>{text}</button>)}
   </div>
  </div>
  <div ref={stage} className="map-stage">
   {onLosChange&&onNumberedChange&&<details className="map-disclosure map-visual-settings" name={disclosureGroup}>
    <summary aria-label="Configuración del mapa" title="Configuración del mapa"><Settings size={18} aria-hidden="true"/></summary>
    <div className="panel">
     <Toggle label="LOS de Bases" checked={showLos} onChange={onLosChange}/>
     <Toggle label="Cuadrícula enumerada" checked={numbered} onChange={onNumberedChange}/>
    </div>
   </details>}
   <details className="map-disclosure map-notifications" name={disclosureGroup}>
    <summary aria-label="Notificaciones del mapa" title="Notificaciones del mapa">
     <AlertBell size={18} className={priorityIncident?'map-bell-active':undefined} aria-hidden="true"/>
    </summary>
    {priorityIncident?<MapAlert key={priorityIncident.id} incident={priorityIncident}
     additional={activeIncidents.length-1} resolve={resolveIncident} canResolve={canResolve}/>
     :<aside className="map-alert">No hay alertas activas.</aside>}
   </details>
   {(laserError||summary)&&<p className="detection-summary" role="status">{laserError||summary}</p>}
   <MapDrawing {...{people,hardware,blocked,mode,highlight,inspect,playing,noise,camera,showLos,numbered,readOnly,equipment,activeAudio}}
    onToggle={d=>{setCard(null);onToggle(d)}} onClear={()=>setCard(null)}/>
   {card&&(person||device)&&<InfoPopover key={`${card.type}-${card.id}`} card={card} onClose={()=>setCard(null)}>
    {person?<PersonInfo person={person}/>:<>
     <DeviceInfo device={device} state={hardware[device.id]} noise={noise?.device===device.id}/>
     {onControls&&<button type="button" className="primary-button" onClick={()=>onControls(device)}>Controles<ChevronRight size={15}/></button>}
    </>}
   </InfoPopover>}
  </div>
  <div className="zoom-controls" aria-label="Zoom del mapa">
   <button aria-label="Acercar mapa" onClick={()=>changeZoom(zoom+10)} disabled={zoom>=MAX_ZOOM}><Plus size={20}/></button>
   <span>{zoom}%</span>
   <button aria-label="Alejar mapa" onClick={()=>changeZoom(zoom-10)} disabled={zoom<=MIN_ZOOM}><Minus size={20}/></button>
   <button aria-label="Restablecer zoom" onClick={()=>changeZoom(DEFAULT_ZOOM)}><RotateCcw size={18}/></button>
  </div>
 </section>;
}

function MapAlert({incident,additional,resolve,canResolve}){
 const [sending,setSending]=useState(false),[error,setError]=useState('');
 const waiting=sending||awaitingBeamResolution(incident);
 const source=incident.source==='radar'?'Radar':incident.source?.replace(/^nodo/,'Nodo ').replace(/^base/,'Base ');
 const origin=source&&source!=='operador'?source:
  incident.nodeIds?.length===1?beamNodeName(incident.nodeIds[0]):source;
 const category=CATEGORIES[incident.key];

 async function requestResolution(){
  setSending(true);
  setError('');
  try{await resolve(incident.id);}
  catch(err){setError(err.message||'No se pudo solicitar la resolución.');}
  finally{setSending(false);}
 }

 return <aside className="map-alert" style={{borderColor:category.color}} aria-label="Alerta activa de mayor prioridad">
  <div aria-live="polite">
   <strong>{incident.title||category.name}</strong>
   {(origin||additional>0)&&<small>{[origin,additional>0?`+${additional} ${additional===1?'alerta':'alertas'}`:null].filter(Boolean).join(' · ')}</small>}
   {waiting&&<small>Esperando confirmación…</small>}
   {error&&<small role="alert" className="negative">{error}</small>}
  </div>
  <button className="icon-button" type="button" aria-label="Resolver alerta del mapa" title="Resolver alerta"
   disabled={!canResolve||waiting} onClick={requestResolution}><Check size={17} aria-hidden="true"/></button>
 </aside>;
}

function DeviceInfo({device:d,state,noise}){
 const theme=useTheme();
 const node=isNode(d);
 const beam=beamDetectionStatus(state.incomingBeam,state.connected);
 return <div className="device-info">
  <div className="device-info-title">
   <img src={logo(d,theme)} alt=""/>
   <div><h2>{d.name}</h2>{!node&&<span>{d.type}</span>}</div>
  </div>
  {!node&&noise&&<p className="noise-status negative">Ruido extraño detectado</p>}
  <dl>
   <div><dt>Status</dt><dd className={node?'map-node-status':state.statusTone}>
    {node?<><i className={state.connected?'connected':'offline'} aria-hidden="true"/>{state.connected?'Conectado':'Sin conexión'}</>:state.statusLabel}
   </dd></div>
   <div><dt>Posición</dt><dd>({fmt(d.x)}, {fmt(d.y)})</dd></div>
   {node&&<div><dt>Haz</dt><dd className={beam.tone}>{beam.label}</dd></div>}
  </dl>
 </div>;
}

function PersonInfo({person:p}){return <div className="person-info"><h2>{p.label}</h2><p className={p.authorized?'positive':'negative'}>{!p.identified?(p.authorized?'Sin identificar · Con acceso efectivo':'Sin identificar'):p.authorized?'Con acceso autorizado':'Identificada · Sin acceso'}</p><dl><div><dt>Posición</dt><dd>({fmt(p.x)}, {fmt(p.y)})</dd></div>{p.targetId&&<div><dt>Objetivo</dt><dd>{p.targetId}</dd></div>}{p.base&&p.targetId&&<div><dt>Origen</dt><dd>{p.base}</dd></div>}{p.profile&&<div><dt>Puesto</dt><dd>{p.profile.role}</dd></div>}</dl></div>}
function InfoPopover({card,onClose,children}){
 const ref=useRef(null),[position,setPosition]=useState(null);useEffect(()=>{const r=ref.current.getBoundingClientRect();setPosition({left:Math.max(12,Math.min(card.width-r.width-12,card.x-r.width/2)),top:card.y+22+r.height<card.height-12?card.y+22:Math.max(12,Math.min(card.height-r.height-12,card.y-r.height-22))});ref.current.querySelector('button')?.focus({preventScroll:true})},[card]);
 return <aside ref={ref} role="dialog" aria-label={card.type==='person'?'Información de persona':'Información de dispositivo'} className={`map-popover ${position?'positioned':''}`} style={position||{left:12,top:12}} onKeyDown={e=>{if(e.key==='Escape')onClose()}}><button className="popover-close icon-button" aria-label="Cerrar información" onClick={onClose}><X size={18}/></button>{children}</aside>
}
function MapDrawing({people,hardware,blocked,mode,highlight,inspect,playing,noise,camera,showLos,numbered,readOnly,onToggle,onClear,equipment,activeAudio}){
 const theme=useTheme();
 const X=x=>340+x*MAP_UNITS_PER_METER,Y=y=>MAP_ORIGIN_Y-y*MAP_UNITS_PER_METER,technical=mode==='technical';
 const sector=base=>{
  const angle=(base.angle||0)*Math.PI/180;
  const endpoint=offset=>[X(base.x-6*Math.sin(angle+offset)),Y(base.y+6*Math.cos(angle+offset))].join(' ');
  return 'M '+X(base.x)+' '+Y(base.y)+' L '+endpoint(Math.PI/3)+' A 258 258 0 0 1 '+endpoint(-Math.PI/3)+' Z';
 };
 const [baseA,baseB]=['a','b'].map(id=>equipment.find(d=>d.id===id));
 const points=equipment.filter(isNode),allLasers=points.every(d=>{
  const state=hardware[d.id];
  return state.connected&&state.laser&&(!state.incomingBeam||state.incomingBeam.state==='available');
 });
 const xTicks=Array.from({length:Math.max(0,Math.floor((camera.x+camera.width-340)/43)-Math.ceil((camera.x-340)/43)+1)},(_,i)=>Math.ceil((camera.x-340)/43)+i);
 const yTicks=Array.from({length:Math.max(0,Math.floor((MAP_ORIGIN_Y-camera.y)/43)-Math.ceil((MAP_ORIGIN_Y-camera.y-camera.height)/43)+1)},(_,i)=>Math.ceil((MAP_ORIGIN_Y-camera.y-camera.height)/43)+i);
 const hitBand=(d,q)=>{const x1=X(d.x),y1=Y(d.y),x2=X(q.x),y2=Y(q.y),length=Math.hypot(x2-x1,y2-y1),nx=-(y2-y1)/length*11,ny=(x2-x1)/length*11;return [[x1+nx,y1+ny],[x2+nx,y2+ny],[x2-nx,y2-ny],[x1-nx,y1-ny]].map(p=>p.join(',')).join(' ')};
 const keyInspect=(e,type,id)=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();inspect(type,id,e)}};
 return <svg className={`perimeter-svg ${technical?'technical':'simple'}`} viewBox={`${camera.x} ${camera.y} ${camera.width} ${camera.height}`} role="group" aria-label={technical?'Mapa técnico del perímetro':'Mapa simplificado del perímetro'} onClick={e=>{if(!e.target.closest('[data-marker]'))onClear()}}><defs><pattern id="grid" x={X(-7)} y={Y(6)} width="43" height="43" patternUnits="userSpaceOnUse"><path d="M 43 0 H 0 V 43" fill="none" stroke="#35383e" strokeWidth=".65"/></pattern><clipPath id="fieldB"><path d={sector(baseB)}/></clipPath><pattern id="hatch" width="8" height="8" patternUnits="userSpaceOnUse" patternTransform="rotate(35)"><line x1="0" y1="0" x2="0" y2="8" stroke="#adb7c0" strokeWidth="1" opacity=".22"/></pattern></defs>
 {technical&&<><rect className="map-grid" x={camera.x} y={camera.y} width={camera.width} height={camera.height} fill="url(#grid)"/><g className="cartesian-axes" aria-label="Ejes cartesianos"><path d={`M ${camera.x} ${MAP_ORIGIN_Y} H ${camera.x+camera.width} M 340 ${camera.y} V ${camera.y+camera.height}`} fill="none" stroke="#89939f" strokeWidth=".8" opacity=".65"/>{numbered&&<g className="axis-numbers">{xTicks.map(v=><text key={`x${v}`} x={X(v)} y={MAP_ORIGIN_Y+19+camera.labelSize*1.1} textAnchor="middle" style={{fontSize:camera.labelSize}}>{v}</text>)}{yTicks.filter(v=>v!==0).map(v=><text key={`y${v}`} x={340+camera.labelSize*.9} y={Y(v)+camera.labelSize*.35} style={{fontSize:camera.labelSize}}>{v}</text>)}</g>}<text className="axis-label" x={camera.x+camera.width-camera.labelSize*1.7} y={MAP_ORIGIN_Y-camera.labelSize*.8} style={{fontSize:camera.labelSize*1.15}}>X</text><text className="axis-label" x={340-camera.labelSize*1.7} y={camera.y+camera.labelSize*1.5} style={{fontSize:camera.labelSize*1.15}}>Y</text></g>{showLos&&<g className="radar-fields"><path d={sector(baseA)} fill="#7f8994" fillOpacity=".055" stroke="#727e89" strokeOpacity=".45" strokeDasharray="5 5"/><path d={sector(baseB)} fill="#7d8791" fillOpacity=".08" stroke="#939da7" strokeOpacity=".4" strokeDasharray="5 5"/><path d={sector(baseA)} clipPath="url(#fieldB)" fill="url(#hatch)"/></g>}</>}
 <polygon className="laser-zone" points={points.map(p=>`${X(p.x)},${Y(p.y)}`).join(' ')} fill="#f34b54" fillOpacity={allLasers?'.065':'0'}/>
 {points.map(d=>{
  const state=hardware[d.id];
  const receiver=BEAM_RECEIVER['nodo'+d.short];
  const q=points.find(point=>'nodo'+point.short===receiver),on=state.connected&&state.laser;
  const incoming=hardware[q.id].incomingBeam;
  const available=!incoming||incoming.state==='available';
  const broken=incoming?incoming.beam==='blocked':blocked?.[Number(q.short)-1];
  const covered=on&&available;
  const disabled=readOnly||!state.connected||state.laserAvailable===false;
  const angle=Math.atan2(Y(q.y)-Y(d.y),X(q.x)-X(d.x))*180/Math.PI;
  const arrow=`translate(${(X(d.x)+X(q.x))/2} ${(Y(d.y)+Y(q.y))/2}) rotate(${angle})`;
  const stroke=on?'#f34b54':'#626970';
  const laserStatus=!state.connected?'sin conexión':!state.laserKnown?'sin reporte':on?'activo':'inactivo';
  return <g key={d.id} role="button" tabIndex={disabled?-1:0} data-marker="laser" className="laser-control"
    aria-label={disabled?`Láser de ${d.name} hacia ${q.name}: ${laserStatus}${incoming?' · '+incomingBeamLabel(incoming):''}`:`${on?'Apagar':'Encender'} láser de ${d.name}`}
    aria-disabled={disabled}
    onClick={e=>{e.stopPropagation();if(!disabled)onToggle(d)}}
    onKeyDown={e=>{if((e.key==='Enter'||e.key===' ')&&!disabled){e.preventDefault();onToggle(d)}}}>
   <polygon className="beam-hit" points={hitBand(d,q)} fill="transparent"/>
   <line data-laser={d.id} className={`laser-beam ${covered?'on':''}`} x1={X(d.x)} y1={Y(d.y)} x2={X(q.x)} y2={Y(q.y)}
    stroke={stroke} strokeWidth={on?'1.8':'.8'} strokeOpacity={covered?'1':on?'.7':'.45'} strokeDasharray={covered&&!broken?undefined:'5 5'} pointerEvents="none"/>
   <path d="M -4 -3 L 1 0 L -4 3" transform={arrow} stroke={stroke} fill="none" strokeWidth="1.3" opacity={on ? .85 : .55} pointerEvents="none" aria-hidden="true"/>
  </g>;
 })}
 {people.map(p=><g key={p.id} data-marker="person" className="map-person" role="button" tabIndex="0" aria-label={`${p.label}, ${!p.identified?(p.authorized?'sin identificar, con acceso efectivo':'sin identificar'):p.authorized?'con acceso':'sin acceso'}`} onClick={e=>inspect('person',p.id,e)} onKeyDown={e=>keyInspect(e,'person',p.id)}><circle cx={X(p.x)} cy={Y(p.y)} r="19" fill="transparent"/>{p.identified?<RoleIcon role={p.profile.role} allowed={p.authorized} size={32} x={X(p.x)-16} y={Y(p.y)-16} className="registered-person-icon"/>:<text className="person-marker" x={X(p.x)} y={Y(p.y)+7} textAnchor="middle" fill={p.authorized?'var(--person-positive, #57d29a)':'var(--person-negative, #f4767d)'}>?</text>}</g>)}
 {equipment.map(d=>{const node=isNode(d),width=node?22:28,height=node?24:38;const connected=hardware[d.id].connected;const color=connected?(hardware[d.id].ledColor??colors.find(c=>c.id===hardware[d.id].led)?.hex):null;return <g key={d.id} data-marker="device" className={`map-device ${node?'map-node':''} ${highlight===d.id?'highlighted':''} ${connected?'':'offline'}`} role="button" tabIndex="0" aria-label={`Ver ${d.name}`} onClick={e=>inspect('device',d.id,e)} onKeyDown={e=>keyInspect(e,'device',d.id)}><circle className="marker-hit" cx={X(d.x)} cy={Y(d.y)} r="22" fill="transparent"/>{highlight===d.id&&<circle className="highlight-ring" cx={X(d.x)} cy={Y(d.y)} r="24" fill="none" stroke="#e9f2fa" strokeWidth="1.5"/>}<image href={logo(d,theme)} x={X(d.x)-width/2} y={Y(d.y)-height/2} width={width} height={height} preserveAspectRatio="xMidYMid meet"/>{color&&<circle className="led-lit" cx={X(d.x)+10} cy={Y(d.y)-9} r="3" fill={color} style={{filter:`drop-shadow(0 0 3px ${color})`}}/>}{(noise?.device===d.id||activeAudio.includes(d.id))&&<g className="voice-wave" role="img" aria-label={`Ruido extraño en ${d.name}`} transform={`translate(${X(d.x)+19} ${Y(d.y)-29})`}>{[9,16,24,16,9].map((height,i)=><rect key={i} className="voice-bar" x={i*5} y={-height/2} width="3" height={height} rx="1.5" fill="#f77a83" style={{animationDelay:`${i*.1}s`}}/>)}</g>}{playing?.device===d.id&&<circle className="sound-ring" cx={X(d.x)} cy={Y(d.y)} r="20" fill="none" stroke="#aab8c6"/>}</g>})}</svg>
}
