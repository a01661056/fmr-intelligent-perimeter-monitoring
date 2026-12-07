import { awaitingBeamResolution, rankedActiveIncidents } from './notificationModels';
import React, { useState } from 'react';
import { AudioLines, Check, Lock, LockOpen, ShieldCheck, ShieldX, ScanLine, UserRoundSearch, UserRoundX } from 'lucide-react';
import { ACCESS_MODES, CATEGORIES, INCIDENT_STATES, SEVERITIES } from './notificationCatalog';
import EventIcon from './EventIcon';
import './notifications.css';

const icons = { unknown_map:UserRoundSearch, unknown_zone:UserRoundX, denied_zone:ShieldX,
  allowed_zone:ShieldCheck, acoustic_event:AudioLines, lockdown:Lock, release:LockOpen, beam_break:ScanLine };
const nodeName = id => id?.replace(/^nodo/,'Nodo ');
const sourceName = id => nodeName(id)?.replace(/^base/,'Base ');
const beamResolutionLabels={waiting:'Resolución registrada · esperando conexión',pending:'Resolución pendiente en el nodo',
  acknowledged:'Orden de resolución recibida',awaiting_event:'Esperando el evento de resolución del nodo',completed:'Resolución confirmada por el nodo',
  failed:'Resolución física sin confirmar',clear:'Haz restablecido por el nodo',
  superseded:'Solicitud sustituida por el apagado del láser'};
const date = value => Number.isFinite(value) ? new Date(value).toLocaleString('es-MX') : 'Sin fecha';

const severityOrder=['critical','high','medium','info'];
const orderedCategories=Object.entries(CATEGORIES).sort(([,a],[,b])=>
  severityOrder.indexOf(a.severity)-severityOrder.indexOf(b.severity)||a.priority-b.priority);
const automaticCategories=orderedCategories.filter(([key])=>!Object.hasOwn(ACCESS_MODES,key));
const manualModes=orderedCategories.filter(([key])=>Object.hasOwn(ACCESS_MODES,key));

function NotificationIcon({ category, fallback }) {
  const Icon=icons[category];
  const color=CATEGORIES[category]?.color;
  const iconColor=category==='beam_break'?`var(--beam-break-icon-color, ${color})`:color;
  return Icon?<span className="event-type-icon" style={{'--event-color':iconColor}} aria-hidden="true"><Icon size={22}/></span>
    :<EventIcon kind={fallback}/>;
}

function CategoryRow({ categoryKey, saving, active, children }) {
  const category = CATEGORIES[categoryKey];
  return <div className="panel notification-category" aria-busy={saving || undefined}
    style={active ? { borderColor: category.color } : undefined}>
    <NotificationIcon category={categoryKey}/>
    <div className="notification-category-name">
      <strong>{category.name}</strong>
      <small>{SEVERITIES[category.severity]}</small>
    </div>
    {children}
  </div>;
}

export function NotificationControl({ system, ready, canRequest, submit, submitBatch }) {
  const [savingKey, setSavingKey] = useState(null);
  const [error, setError] = useState('');
  const locked = !ready || !canRequest || savingKey !== null;

  async function send(key, operation) {
    if (locked) return;
    setSavingKey(key);
    setError('');
    try {
      await operation();
    } catch (err) {
      setError(err.message || 'No se pudo guardar el cambio.');
    } finally {
      setSavingKey(null);
    }
  }

  function changeMode(key, active) {
    if (locked) return;
    const category = CATEGORIES[key];
    const message = active ? '¿Volver al modo Normal?' : `¿Activar ${category.name}? ${category.description}`;
    if (window.confirm(message)) {
      send(key, () => submit({ action: 'mode', key: active ? 'normal' : key, confirmed: true }));
    }
  }

  const activeKeys=new Set(rankedActiveIncidents(system.incidents).map(incident=>incident.key));

  const isEnabled = key => system.categories?.[key]?.enabled !== false;
  const enabledCount = automaticCategories.filter(([key]) => isEnabled(key)).length;

  function changeAll(enabled) {
    const changes = automaticCategories.filter(([key]) => isEnabled(key) !== enabled)
      .map(([key]) => ({action: 'category', key, enabled}));
    if (changes.length) send('all', () => submitBatch(changes));
  }

  function categoryToggle(key) {
    const enabled=isEnabled(key);
    return <button type="button" className="toggle-switch" role="switch" aria-label={CATEGORIES[key].name}
      aria-checked={enabled} disabled={locked}
      onClick={()=>send(key,()=>submit({action:'category',key,enabled:!enabled}))}><span/></button>;
  }

  return <div className="notification-center">
    {!ready && <p className="real-module-message">Motor de notificaciones sin conexión.</p>}
    {ready && !canRequest && <p className="real-module-message">Esta cuenta tiene acceso de consulta.</p>}
    {error && <p className="operation-notice negative" role="alert">{error}</p>}
    <div className="notification-bulk-actions" role="group" aria-label="Categorías automáticas" aria-busy={savingKey==='all'}>
      <button type="button" className="secondary-button" disabled={locked || enabledCount===0}
        onClick={()=>changeAll(false)}>Desactivar todas</button>
      <button type="button" className="secondary-button" disabled={locked || enabledCount===automaticCategories.length}
        onClick={()=>changeAll(true)}>Activar todas</button>
    </div>
    {automaticCategories.map(([key])=><CategoryRow key={key} categoryKey={key} saving={savingKey===key} active={activeKeys.has(key)}>
      {categoryToggle(key)}
    </CategoryRow>)}
    <section className="notification-manual-modes" aria-labelledby="manual-modes-title">
      <h2 id="manual-modes-title">Modos manuales</h2>
      {manualModes.map(([key, category]) => {
        const active = system.mode?.value === key;
        const label = active ? 'Desactivar' : 'Activar';
        return <CategoryRow key={key} categoryKey={key} saving={savingKey === key} active={activeKeys.has(key)}>
            <button type="button" className="secondary-button" disabled={locked}
              aria-label={active ? `Desactivar ${category.name}` : `Activar ${category.name}`}
              onClick={() => changeMode(key, active)}>{label}</button>
        </CategoryRow>;
      })}
    </section>
  </div>;
}

export function NotificationHistory({events,read,markRead,clearHistory,canClearHistory,hasActiveIncidents=events.some(event=>event.status==='active'&&/^incident_[0-9]+$/.test(event.id)),canMarkRead=true,focusId=null,canResolve=false,resolveIncident}){
  const [severity,setSeverity]=useState('');
  const [status,setStatus]=useState(()=>focusId?'':'active');
  const [error,setError]=useState('');
  const [clearing,setClearing]=useState(false);
  const [resolving,setResolving]=useState(null);
  const rows=events.filter(event=>
    (!severity||severity===event.severity)&&(!status||status===event.status));

  const unreadIds=canMarkRead?events.filter(event=>!read[event.id]).map(event=>event.id):[];
  const hasSomethingToClear=hasActiveIncidents||unreadIds.length>0;

  async function acknowledge(id){
    if(read[id]||!canMarkRead)return;
    try{await markRead(id);setError('');}
    catch{setError('No se pudo guardar el estado de lectura.');}
  }

  async function clear(){
    if(!canClearHistory||clearing||!hasSomethingToClear)return;
    setClearing(true);
    setError('');
    try{await clearHistory(unreadIds);}
    catch{setError('No se pudo limpiar el historial.');}
    finally{setClearing(false);}
  }

  async function resolve(event){
    if(!canResolve||resolving||awaitingBeamResolution(event))return;
    setResolving(event.id);
    setError('');
    try{await resolveIncident(event.id);await acknowledge(event.id);}
    catch(err){setError(err.message||'No se pudo resolver la notificación.');}
    finally{setResolving(null);}
  }

  return <>
    <div className="history-actions">
      <button type="button" className="secondary-button" disabled={!canClearHistory||clearing||!hasSomethingToClear}
        onClick={clear}>{clearing?'Limpiando…':'Limpiar notificaciones'}</button>
    </div>
    <div className="real-event-filters history-filters">
      <label>Severidad<select aria-label="Filtrar severidad" value={severity} onChange={e=>setSeverity(e.target.value)}>
        <option value="">Todas</option>{severityOrder.map(key=><option key={key} value={key}>{SEVERITIES[key]}</option>)}
      </select></label>
      <label>Estado<select aria-label="Filtrar estado" value={status} onChange={e=>setStatus(e.target.value)}>
        <option value="active">Activas</option><option value="resolved">Resueltas</option><option value="">Todas</option>
      </select></label>
    </div>
    {error&&<p role="alert" className="real-module-message negative">{error}</p>}
    <section className="panel notification-history" aria-label="Historial de notificaciones">
      {rows.length===0&&<p className="empty-state">No hay notificaciones para estos filtros.</p>}
      {rows.map(event=>{
        const unread=canMarkRead&&!read[event.id];
        const waiting=resolving===event.id||awaitingBeamResolution(event);
        const source=sourceName(event.source);
        const delivery=beamResolutionLabels[event.beamDelivery?.state];
        return <article key={event.id} className="notification-history-row" data-focused={event.id===focusId||undefined}>
          <NotificationIcon category={event.key} fallback={event.kind}/>
          <div className="notification-history-main">
            {unread?<button type="button" className="notification-read-title"
              title="Marcar como leída" onClick={()=>acknowledge(event.id)}>{event.title}</button>:<strong>{event.title}</strong>}
            <small>{[SEVERITIES[event.severity],INCIDENT_STATES[event.status]??'Sin confirmación',source].filter(Boolean).join(' · ')}</small>
            <small>{date(event.createdAt)}</small>
            {(waiting||delivery||event.resolutionReason)&&<small role={waiting?'status':undefined}>
              {resolving===event.id?'Solicitando resolución…':waiting?delivery: event.resolutionReason||delivery}
            </small>}
          </div>
          {unread&&<i className="unread-dot" title="No leída" aria-label="No leída"/>}
          {event.status==='active'&&/^incident_[0-9]+$/.test(event.id)&&<button type="button" className="icon-button resolve-notification"
            aria-label="Resolver notificación" title={waiting?'Esperando confirmación':'Resolver'}
            disabled={!canResolve||resolving!==null||waiting} onClick={()=>resolve(event)}>
            <Check size={17} aria-hidden="true"/>
          </button>}
        </article>;
      })}
    </section>
  </>;
}
