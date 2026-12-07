export const SEVERITIES = {
  info: 'Informativa', medium: 'Media', high: 'Alta', critical: 'Crítica',
};
export const INCIDENT_STATES = { active: 'Activa', resolved: 'Resuelta', unconfirmed: 'Sin confirmación' };
export const ACCESS_MODES = { normal: 'Normal', lockdown: 'Lockdown', release: 'Liberación' };
export const NODE_IDS = ['nodo1', 'nodo2', 'nodo3'];
export const BASE_IDS = ['baseA', 'baseB'];

export const CATEGORIES = {
  unknown_map: {
    pattern: '01', name: 'Persona sin ID en el mapa', severity: 'info', color: '#2563EB', priority: 8,
    description: 'Aparece una trayectoria sin identificar fuera del perímetro.',
    led: 'Fijo', ledMs: 5000, notes: [[1000,150],[0,100],[1300,150]], target: 'nearest',
  },
  unknown_zone: {
    pattern: '02', name: 'Persona sin ID dentro de la zona', severity: 'high', color: '#F97316', priority: 4,
    description: 'Una trayectoria sin identificar está dentro del perímetro y no tiene acceso efectivo.',
    led: 'Parpadeo de 400 ms encendido y 400 ms apagado', ledMs: null,
    notes: [[1200,500],[0,250],[900,500],[0,250],[700,1500]], target: 'all',
  },
  denied_zone: {
    pattern: '03', name: 'Persona con ID sin acceso dentro de la zona', severity: 'critical', color: '#EF4444', priority: 2,
    description: 'Una persona identificada está dentro del perímetro sin permiso efectivo.',
    led: 'Parpadeo de 150 ms encendido y 150 ms apagado', ledMs: null,
    notes: [[1800,180],[0,120],[1800,180],[0,120],[1800,180],[0,400]], repeat: true, target: 'all',
  },
  allowed_zone: {
    pattern: '04', name: 'Persona con ID con acceso dentro de la zona', severity: 'info', color: '#22C55E', priority: 7,
    description: 'Una persona identificada obtiene acceso efectivo dentro del perímetro.',
    led: 'Fijo', ledMs: 5000, resolveMs: 5000,
    notes: [[800,200],[0,100],[1200,200],[0,100],[1600,200]], target: 'all',
  },
  acoustic_event: {
    pattern: '05', name: 'Evento acústico', severity: 'medium', color: '#EAB308', priority: 5,
    description: 'La STM32 de una base reporta un evento acústico sostenido.',
    led: 'Pulso gradual de 2 s', ledMs: null,
    notes: [[1500,400],[0,300],[1500,400],[0,300],[1500,600]], target: 'nearest',
  },
  lockdown: {
    pattern: '06', name: 'Lockdown', severity: 'critical', color: '#8B5CF6', priority: 1,
    description: 'Deniega el acceso efectivo de todas las personas. Es un modo de señalización y monitoreo.',
    led: 'Pulso de 800 ms encendido y 400 ms apagado', ledMs: null,
    notes: [[600,800],[0,200],[600,800],[0,200],[1300,800],[0,600]], repeat: true, target: 'all',
  },
  release: {
    pattern: '07', name: 'Liberación', severity: 'info', color: '#06B6D4', priority: 6,
    description: 'Permite el acceso efectivo de todas las personas mientras esté activa.',
    led: 'Fijo', ledMs: null, notes: [[1600,250],[0,100],[1200,250],[0,100],[800,300],[0,100],[1100,400]],
    target: 'all',
  },
  beam_break: {
    pattern: '08', name: 'Interrupción de haz láser', severity: 'high', color: '#E8F4FF', priority: 3,
    description: 'Un nodo detecta que dejó de recibir el haz láser esperado.',
    led: 'Doble destello de 150 ms', ledMs: null,
    notes: [[2100,180],[0,160],[1700,180],[0,160],[2100,180],[0,160],[1700,180]], target: 'selected',
  },
};

export const soundDuration = category => category.notes.reduce((ms, [, duration]) => ms + duration, 0);

export function effectiveAccess(person, mode) {
  if (mode === 'release') return true;
  if (mode === 'lockdown') return false;
  return person.identified === true && person.authorized === true;
}
