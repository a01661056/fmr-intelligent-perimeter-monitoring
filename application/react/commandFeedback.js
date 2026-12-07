// Keep observed command transitions above device/tab components: opening a node
// must not replay historical success or failure indicators.
export function updateCommandFeedback(previous,commands,now,onlineDevices){
 const next={};
 for(const command of commands){
  const before=previous?.[command.id];
  const terminal=command.status==='completed'||command.status==='failed';
  const changed=!before||before.status!==command.status;
  const at=terminal&&onlineDevices.has(command.device)?(changed?(previous===null?null:now):before.at):null;
  next[command.id]={status:command.status,at};
 }
 if(previous!==null&&Object.keys(previous).length===Object.keys(next).length&&Object.keys(next).every(id=>previous[id]?.status===next[id].status&&previous[id]?.at===next[id].at))return previous;
 return next;
}
export function feedbackDuration(status){return status==='completed'?2400:status==='failed'?5400:0}
export function feedbackRemaining(status,at,now){return typeof at==='number'?Math.max(0,feedbackDuration(status)-(now-at)):0}
