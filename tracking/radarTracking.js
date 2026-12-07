export const distance = (a, b) => Math.hypot(a.x - b.x, a.y - b.y);

function assignment(left, right, cost, margin) {
  const options = [];
  function visit(i, used, pairs, total) {
    if (i === left.length) { options.push({ pairs, total }); return; }
    visit(i + 1, used, pairs, total);
    for (let j = 0; j < right.length; j++) {
      if (used.has(j)) continue;
      const edge = cost(left[i], right[j]);
      if (!Number.isFinite(edge)) continue;
      used.add(j);
      visit(i + 1, used, [...pairs, [i, j]], total + edge);
      used.delete(j);
    }
  }
  // At most six previously visible targets and six new observations.
  visit(0, new Set(), [], 0);
  options.sort((a, b) => b.pairs.length - a.pairs.length || a.total - b.total);
  const best = options[0];
  const alternatives = options.filter(o => o.pairs.length === best.pairs.length && o.total <= best.total + margin);
  const certain = best.pairs.filter(([i, j]) => alternatives.every(o => o.pairs.some(([a, b]) => a === i && b === j)));
  const ambiguous = new Set(alternatives.flatMap(o => o.pairs.filter(([i, j]) => !certain.some(([a, b]) => a === i && b === j)).map(([, j]) => j)));
  return { certain, ambiguous };
}

function observation(points) {
  const ts = Math.max(...points.map(p => p.ts));
  const weights = points.map(p => 1 / (1 + (ts - p.ts) / 250));
  const mean = axis => points.reduce((sum, p, i) => sum + p[axis] * weights[i], 0) / weights.reduce((a, b) => a + b);
  return { x: mean('x'), y: mean('y'), ts, sources: points.map(p => p.base), points };
}

export function fuseFrames(a, b, config) {
  const left = a?.points ?? [], right = b?.points ?? [];
  const { certain } = assignment(left, right, (p, q) => {
    const d = distance(p, q), lag = Math.abs(p.ts - q.ts);
    return d <= config.fusionDistance && lag <= config.fusionTime ? d + 0.12 * lag / config.fusionTime : Infinity;
  }, config.fusionMargin);
  return [
    ...certain.map(([i, j]) => observation([left[i], right[j]])),
    ...left.filter((_, i) => !certain.some(([matched]) => i === matched)).map(p => observation([p])),
    ...right.filter((_, j) => !certain.some(([, matched]) => j === matched)).map(p => observation([p])),
  ];
}

const PREDICTION_SECONDS = 0.6;

function prediction(track, time) {
  const seconds = Math.max(0, Math.min(PREDICTION_SECONDS, (time - track.ts) / 1000));
  return { x: track.x + track.vx * seconds, y: track.y + track.vy * seconds };
}
function trackCost(track, target, config) {
  const age = Math.max(0, (target.ts - track.ts) / 1000);
  const direct = distance(track, target);
  // A longer retention window cannot increase the recovery radius indefinitely.
  const recoveryAge = track.visible ? age : Math.min(age, PREDICTION_SECONDS);
  if (direct > config.trackDistance + config.trackSpeed * recoveryAge) return Infinity;
  return distance(prediction(track, target.ts), target) + (track.visible ? 0 : 0.06);
}

function advance(track, point) {
  const seconds = (point.ts - track.ts) / 1000;
  const speed = seconds > 0.04 ? { x: (point.x - track.x) / seconds, y: (point.y - track.y) / seconds } : null;
  const cap = speed ? Math.max(1, Math.hypot(speed.x, speed.y) / 3) : 1;
  return {
    ...track, ...point, ts: Math.max(track.ts, point.ts), visible: true,
    vx: speed ? track.vx * 0.35 + 0.65 * speed.x / cap : track.vx,
    vy: speed ? track.vy * 0.35 + 0.65 * speed.y / cap : track.vy,
  };
}

export function advanceTracks(state, observations, now, config) {
  const candidates = state.tracks.filter(t => now - t.ts <= config.trackAge)
    .sort((a, b) => Number(b.visible) - Number(a.visible) || b.ts - a.ts).slice(0, 6);
  const { certain, ambiguous } = assignment(candidates, observations, (t, o) => trackCost(t, o, config), config.trackMargin);
  const tracks = candidates.map((track, i) => {
    const match = certain.find(([index]) => index === i);
    return match ? advance(track, observations[match[1]]) : { ...track, visible: false };
  });
  let nextId = state.nextId;
  for (const [j, point] of observations.entries()) {
    if (certain.some(([, index]) => index === j) || ambiguous.has(j)) continue;
    tracks.push({ ...point, id: 'radar-' + nextId++, visible: true, vx: 0, vy: 0, identity: null });
  }
  return { nextId, tracks };
}
