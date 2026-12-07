// Source excerpt: radar types and frame extraction. Sensor health remains upstream.
export const BASE_KEYS = ['baseA', 'baseB'];
export const RADAR_SLOTS = ['s1', 's2', 's3'];

export function radarFrame(base, status, pose) {
  const { state, record, ts } = status.sensors.rad;
  if (state !== 'online') return null;
  const slots = RADAR_SLOTS.filter(s => Object.hasOwn(record, s));
  if (record.count === 0) return { base, ts, points: [] };
  const points = [];
  for (const slot of slots) {
    const point = record[slot];
    points.push({ ...toGlobal(point, pose), v: point.v, ts, base, slot });
  }
  return { base, ts, points };
}

export function toGlobal(point, pose) {
  const angle = pose.angle * Math.PI / 180;
  const x = point.x / 1000, y = point.y / 1000;
  return {
    x: pose.x + x * Math.cos(angle) - y * Math.sin(angle),
    y: pose.y + x * Math.sin(angle) + y * Math.cos(angle),
  };
}
