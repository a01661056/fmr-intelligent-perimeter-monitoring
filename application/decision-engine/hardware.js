import { BASE_IDS, CATEGORIES, NODE_IDS, soundDuration } from '../src/notificationCatalog.js';
import { telemetryFor } from '../src/deviceTelemetry.js';
import { localBeamWinner } from './beamIncidents.js';
import { BASE_KEYS, readBase } from '../src/baseTelemetry.js';

const telemetry = (id, devices, now) =>
  telemetryFor(id, devices, { now, user: true, phase: 'ready', linked: true });

export const ACK_TIMEOUT_MS = 45_000;
const PATTERN_TIMEOUT_MS = 8_000;
const MAX_ATTEMPTS = 2;
const ACK_STATES = new Set(['acknowledged','completed','failed']);

export function hardwareStatus(input, now, config, enabled, recalibrationEnabled) {
  const devices = input.devices ?? {};
  const gateway = telemetry('a', devices, now);
  const nodes = Object.fromEntries(NODE_IDS.map((id, i) => {
    const observed = telemetry('n' + (i + 1), devices, now);
    const device = devices[observed.key] ?? {};
    return [id, {
      online: gateway.state === 'online' && observed.state === 'online',
      session: typeof device.pattern?.bootId==='string'?device.pattern.bootId:'',
      observedRevision: Number.isInteger(device.lastAck?.revision)&&device.lastAck.revision>0 ? device.lastAck.revision : 0,
      reportedPattern:typeof device.pattern?.id==='string'&&/^0[0-8]$/.test(device.pattern.id)?device.pattern:null,
      beamControl: enabled && devices.baseA?.capabilities?.beamAlertV2===true &&
        device.capabilities?.beamAlertV2===true,
      remoteBeam: devices.baseA?.capabilities?.alertPatternP08===true &&
        device.capabilities?.alertPatternP08===true,
      supported: enabled && devices.baseA?.capabilities?.alertPatternV2 === true &&
        device.capabilities?.alertPatternV2 === true,
    }];
  }));
  const bases = Object.fromEntries(BASE_KEYS.map(base => [base, readBase(base, devices[base], gateway.state, now, config)]));
  const recalibration = Object.fromEntries(BASE_IDS.map(base => [base, {
    online: bases[base].stm === 'online' &&
      devices[base]?.health?.faults?.mic !== true && (base === 'baseA' || bases[base].ble === 'online'),
    supported: recalibrationEnabled && devices.baseA?.capabilities?.micRecalibrate === true &&
      devices[base]?.health?.proto === 2 && devices[base]?.health?.capabilities?.micRecalibrate === true,
  }]));
  return { nodes, bases, recalibration };
}

export function winningIncident(incidents, node, now, includeLocal=true,includeRemoteBeam=true) {
  return Object.values(incidents).filter(incident => {
    if ((!includeLocal&&incident.autonomous)||(!includeRemoteBeam&&incident.key==='beam_break')||incident.status !== 'active' || !incident.nodeIds?.includes(node)) return false;
    const category = CATEGORIES[incident.key];
    return category && (category.ledMs === null || now < incident.createdAt + category.ledMs);
  }).sort((a,b) => CATEGORIES[a.key].priority - CATEGORIES[b.key].priority ||
    a.createdAt - b.createdAt || a.id.localeCompare(b.id))[0];
}

function queue(runtime, id, payload) {
  runtime.outbox[id] = payload;
}

export function reconcileNodes(publicState, runtime, input, hardware, now) {
  for (const node of NODE_IDS) {
    const winner = winningIncident(publicState.incidents, node, now, false, hardware[node].remoteBeam);
    const local=localBeamWinner(publicState.incidents,node);
    const prior = runtime.nodes[node] ?? {};
    const desired = winner?.id ?? '';
    const previousCommand = input.commands?.[prior.commandId];
    const status = previousCommand?.status;
    const timedOut = prior.commandId && now - prior.sentAt > PATTERN_TIMEOUT_MS && !['completed','failed'].includes(status);
    const readiness = hardware[node].online ? hardware[node].supported ? 'ready' : 'incompatible' : 'offline';
    const retry = (status === 'failed' || timedOut) && prior.attempt < MAX_ATTEMPTS;
    const desiredChanged = prior.desired !== desired;
    const reconnect = prior.readiness !== 'ready' || prior.session !== hardware[node].session;
    const reported=hardware[node].reportedPattern;
    const shouldApply = winner || prior.commandId || (reported&&reported.id!=='00');
    let next = { ...prior, desired, readiness, session:hardware[node].session };
    if (readiness === 'ready' && shouldApply && (desiredChanged || reconnect || retry)) {
      if(prior.commandId)delete runtime.outbox[prior.commandId];
      const revision = Math.max(prior.revision??0,hardware[node].observedRevision??0)+1;
      const category = winner ? CATEGORIES[winner.key] : null;
      const remaining = category ? Math.max(0, winner.createdAt + soundDuration(category) - now) : 0;
      const played = category ? [node, winner.id].join('_') : '';
      const playSound = !!category && (category.repeat === true || (remaining > 0 && !runtime.played[played]));
      const id = 'v7_pattern_' + node + '_' + revision;
      next = { ...next, revision, commandId: id, sentAt: now, appliedIntent:category?desired:'',
        attempt: desiredChanged || reconnect ? 1 : (prior.attempt ?? 0)+1 };
      if (played && playSound && !category.repeat) runtime.played[played] = winner.id;
      queue(runtime,id,{
        device:node, action:'alert_pattern', requestedBy:'notification-engine', status:'pending', createdAt:now,
        expiresAt:now+PATTERN_TIMEOUT_MS, revision, incidentId:category?desired:'', pattern:category?.pattern ?? '00',
        ledRemainingMs:!category ? 0 : category.ledMs===null ? -1 : Math.max(0,winner.createdAt+category.ledMs-now),
        soundRemainingMs:playSound ? category.repeat ? -1 : remaining : 0,
        playSound, repeatSound:playSound && category.repeat===true,
      });
    }
    runtime.nodes[node] = next;
    const applied = input.commands?.[next.commandId]?.status;
    const delivery = readiness !== 'ready' ? readiness
      : !next.commandId ? 'idle'
      : ['completed','failed'].includes(applied) ? applied
      : now - next.sentAt > PATTERN_TIMEOUT_MS ? 'failed'
      : ACK_STATES.has(applied) ? applied : 'pending';
    publicState.delivery[node] = {
      remoteBeamSupported:hardware[node].supported&&hardware[node].remoteBeam,
      state:!desired && !next.commandId ? readiness==='ready'?'idle':readiness : delivery,
      ...(local ? { localIncidentId:local.id } : {}),
      ...(desired ? { incidentId:desired, pattern:CATEGORIES[winner.key].pattern } : {}),
      ...(next.commandId ? { commandId:next.commandId, revision:next.revision } : {}),
      ...(readiness==='ready'&&reported?{reported:{id:reported.id,led:reported.led===true,buzz:reported.buzz===true}}:{}),
    };
  }
}

export function requestRecalibration({ publicState, runtime, input, hardware, now }, base, uid, requestId) {
  if (!BASE_IDS.includes(base)) throw Error('Elige una base válida.');
  if (!hardware[base].online || !hardware[base].supported) throw Error('La base requiere conexión y firmware compatible.');
  const previous = publicState.recalibration[base];
  if (previous && ['pending','acknowledged','running'].includes(previous.state)) throw Error('Ya hay una recalibración en curso.');
  if (Object.values(publicState.incidents).some(i => i.status==='active' && [ 'denied_zone','lockdown' ].includes(i.key))) {
    throw Error('Resuelve el incidente crítico antes de recalibrar.');
  }
  const id = 'v7_cal_' + requestId;
  const sensor=readBase(base,input.devices?.[base],'online',now,{}).sensors.mic;
  const limits=sensor.thresholds??previous?.limits;
  publicState.recalibration[base] = { commandId:id, state:'pending', requestedAt:now, ...(limits?{limits}:{}),
    ...(previous?.lastCalibrationAt?{lastCalibrationAt:previous.lastCalibrationAt}:{}) };
  queue(runtime,id,{
    device:base, action:'mic_recalibrate', requestedBy:uid, status:'pending',
    createdAt:now, expiresAt:now+ACK_TIMEOUT_MS,
  });
}

export function refreshRecalibrations(publicState, input, now) {
  for (const base of BASE_IDS) {
    const current=publicState.recalibration[base];
    if (!current || ['completed','failed'].includes(current.state)) continue;
    const order=input.commands?.[current.commandId];
    const report=input.devices?.[base]?.mic?.calibration;
    const same=report?.commandId===current.commandId;
    const limits=input.devices?.[base]?.mic?.thresholds;
    const published=limits&&[limits.lowRms,limits.highRms].every(rms=>Number.isFinite(rms)&&rms>=0&&rms<=4095)&&
      limits.lowRms<=limits.highRms&&limits.ts>=report?.lastCalibrationAt;
    if (order?.status==='completed' && same && report.state==='success' && published &&
        Number.isFinite(report.lastCalibrationAt) && report.lastCalibrationAt>=current.requestedAt) {
      publicState.recalibration[base]={...current,state:'completed',lastCalibrationAt:report.lastCalibrationAt};
    } else if (order?.status==='failed' || (same && report.state==='failed') || now-current.requestedAt>ACK_TIMEOUT_MS) {
      publicState.recalibration[base]={...current,state:'failed',
        reason:order?.status==='failed'||same&&report.state==='failed'?'La base reportó un fallo.':'No llegó una confirmación final.'};
    } else if (same && report.state==='running') {
      publicState.recalibration[base]={...current,state:'running'};
    } else if (order?.status==='acknowledged'&&current.state==='pending') {
      publicState.recalibration[base]={...current,state:'acknowledged'};
    }
  }
}
