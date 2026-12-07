// Source excerpt: defaults and normalization. Browser persistence omitted.
import { devices } from './data.js';

export const DEFAULT_TRACKING = {
  poses: Object.fromEntries(devices.filter(d => d.id === 'a' || d.id === 'b')
    .map(d => [d.id === 'a' ? 'baseA' : 'baseB', { x: d.x, y: d.y, angle: 0, nfcX: null, nfcY: null }])),
  fusionDistance: 1, fusionTime: 500, fusionMargin: 0.12,
  radarAge: 1800, micAge: 3500, nfcAge: 15_000,
  trackAge: 5000, trackDistance: 0.65, trackSpeed: 2.2, trackMargin: 0.15,
  nfcDistance: 1.5, nfcMargin: 0.25, nfcWait: 15000, nfcObservationAge: 550,
};
export const EDITABLE_TRACKING = [
  ['fusionDistance', 'Maximum fusion distance (m)', 0.1, 1.5, 0.05],
  ['fusionTime', 'Fusion time offset (ms)', 100, 1200, 50],
  ['nfcDistance', 'Maximum reader distance (m)', 0.1, 3, 0.05],
  ['nfcMargin', 'Minimum NFC candidate separation (m)', 0.05, 1, 0.05],
  ['nfcWait', 'NFC association wait (s)', 200, 30000, 100, 1000],
  ['trackAge', 'Temporary track loss window (s)', 1000, 30000, 100, 1000],
];
export function normalizeTracking(saved) {
  if (!saved || typeof saved !== 'object') return DEFAULT_TRACKING;
  const config = { ...DEFAULT_TRACKING, poses: { ...DEFAULT_TRACKING.poses } };
  for (const [key, , min, max] of EDITABLE_TRACKING) {
    if (Number.isFinite(saved[key]) && saved[key] >= min && saved[key] <= max) config[key] = saved[key];
  }
  for (const base of Object.keys(config.poses)) {
    const pose = saved.poses?.[base];
    if (!pose || ![pose.x, pose.y].every(value => Number.isFinite(value) && Math.abs(value) <= 8) ||
        !Number.isFinite(pose.angle) || Math.abs(pose.angle) > 360) continue;
    const reader = [pose.nfcX, pose.nfcY];
    const readerSet = reader.every(value => Number.isFinite(value) && Math.abs(value) <= 8);
    config.poses[base] = { x: pose.x, y: pose.y, angle: pose.angle,
      nfcX: readerSet ? pose.nfcX : null, nfcY: readerSet ? pose.nfcY : null };
  }
  return config;
}
