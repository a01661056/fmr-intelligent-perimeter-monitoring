import { BASE_KEYS } from './baseTelemetry.js';
import { normalizeUid } from './realModels.js';
import { distance } from './radarTracking.js';

export function tagUid(value) {
  try { return normalizeUid(value); } catch { return null; }
}

export function resolveTag(uid, tags, profiles) {
  const matches = tags.filter(tag => tagUid(tag.uid) === uid);
  return matches.length === 1 ? profiles.find(profile => profile.id === matches[0].personId) : null;
}

function readerEvent(previous, sensor, now, config) {
  if (sensor.state !== 'online' || typeof sensor.record?.present !== 'boolean') return previous;
  if (previous?.ts > sensor.ts) return previous;
  const uid = sensor.record.present ? tagUid(sensor.record.uid) : null;
  if (sensor.record.present && !uid) return previous;
  if (uid === previous?.uid) return { ...previous, ts: sensor.ts };
  // Removing the card updates presence without cancelling a recent presentation.
  if (!uid) return { ...previous, uid, ts: sensor.ts, pendingUid: previous?.pendingUid ?? previous?.uid ?? null };
  const deadline = sensor.ts + config.nfcWait;
  return { uid, ts: sensor.ts, pendingUid: uid, deadline, result: now <= deadline ? 'pending' : 'expired' };
}

export function updateNfc(tracks, readers, bases, tags, profiles, now, config) {
  const nextReaders = {};
  const proposals = [];
  for (const base of BASE_KEYS) {
    const sensor = bases[base].sensors.N;
    const reader = readerEvent(readers[base], sensor, now, config);
    if (!reader) continue;
    nextReaders[base] = { ...reader };
    if (reader.result !== 'pending') continue;
    if (now > reader.deadline) {
      nextReaders[base].result = reader.issue || 'expired';
      continue;
    }
    const uid = reader.pendingUid ?? reader.uid;
    if (!uid) continue;
    const profile = resolveTag(uid, tags, profiles);
    if (!profile) { nextReaders[base].issue = 'unknown'; continue; }
    const pose = config.poses[base];
    const origin = pose.nfcX !== null && pose.nfcY !== null ? { x: pose.nfcX, y: pose.nfcY } : pose;
    const candidates = tracks.filter(t => t.visible && now - t.ts <= config.nfcObservationAge)
      .map(t => ({ track: t, meters: distance(t, origin) }))
      .filter(c => c.meters <= config.nfcDistance).sort((a,b) => a.meters - b.meters);
    if (!candidates.length) { nextReaders[base].issue = 'expired'; continue; }
    const hiddenNearReader = tracks.some(t => !t.visible && now - t.ts <= config.trackAge &&
      distance(t, origin) <= Math.min(config.nfcDistance, candidates[0].meters + config.nfcMargin));
    if (hiddenNearReader || (candidates[1] && candidates[1].meters - candidates[0].meters < config.nfcMargin)) {
      nextReaders[base].issue = 'ambiguous';
      continue;
    }
    const track = candidates[0].track;
    if ((track.identity && (track.identity.uid !== uid || track.identity.profileId !== profile.id)) ||
        tracks.some(t => t.id !== track.id && (t.identity?.uid === uid || t.identity?.profileId === profile.id))) {
      nextReaders[base].issue = 'conflict';
      continue;
    }
    proposals.push({ base, track, profile, uid });
  }
  const links = new Map();
  for (const p of proposals) {
    const conflict = proposals.some(q => q !== p && (
      (p.track.id === q.track.id && p.uid !== q.uid) ||
      (p.track.id !== q.track.id && (p.uid === q.uid || p.profile.id === q.profile.id))
    ));
    if (conflict) { nextReaders[p.base].issue = 'ambiguous'; continue; }
    links.set(p.track.id, p.track.identity ?? { uid: p.uid, profileId: p.profile.id, base: p.base });
    nextReaders[p.base].result = 'linked';
  }
  return {
    readers: nextReaders,
    tracks: tracks.map(track => links.has(track.id) ? { ...track, identity: links.get(track.id) } : track),
  };
}

export function trackedPerson(track, tags, profiles) {
  const resolved = track.identity && resolveTag(track.identity.uid, tags, profiles);
  const profile = resolved?.id === track.identity?.profileId ? resolved : null;
  return {
    ...track, targetId: track.id.replace('radar-', 'R'), base: track.sources.map(s => s.replace('base', 'Base ')).join(' + '),
    label: profile?.name || 'Human detection', profile, profileId: profile?.id || null,
    identified: Boolean(profile), authorized: profile?.allowed === true,
  };
}
