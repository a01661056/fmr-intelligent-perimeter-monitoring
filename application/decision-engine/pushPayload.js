import { validIncidentId } from '../src/notificationLinks.js';
import { SEVERITIES } from '../src/notificationCatalog.js';

export function pushPayload(incident){
  if(!validIncidentId(incident.incidentId)||!Object.hasOwn(SEVERITIES,incident.severity)||typeof incident.title!=='string'){
    throw Error('Incidente no válido para push.');
  }
  return {incidentId:incident.incidentId,title:incident.title,severity:incident.severity};
}
