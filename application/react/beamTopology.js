// Canonical RTDB keys for the fixed physical topology.
export const BEAM_RECEIVER = Object.freeze({nodo1:'nodo2',nodo2:'nodo3',nodo3:'nodo1'});
export const BEAM_EMITTER = Object.freeze(Object.fromEntries(
  Object.entries(BEAM_RECEIVER).map(([source,receiver])=>[receiver,source])
));
export const BEAM_LINK_STATES = ['unknown','inhibited','source_off','stabilizing','available'];
export const BEAM_LINK_REASONS = ['none','sync_pending','intentional_off','stabilizing','stale','incompatible','optical_unknown','coordination_failed'];
export const BEAM_SOURCE_STATES = ['on','off','unknown'];
export const LASER_COORDINATION_STATES = ['inhibiting','switching','syncing','stabilizing','completed','failed'];
export const LASER_COORDINATION_REASONS = ['none','incompatible','offline','timeout','rejected','expired','uncertain','sync_failed'];
export const LASER_COMMAND_WINDOW = 30_000;
export const laserAction = action => action === 'laser_on' || action === 'laser_off';
export const beamNodeName = id => 'Nodo '+id.slice(-1);
