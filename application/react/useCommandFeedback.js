import {useEffect,useState} from 'react';
import {updateCommandFeedback} from './commandFeedback';
const targets={a:'baseA',b:'baseB',n1:'nodo1',n2:'nodo2',n3:'nodo3'};
export function useCommandFeedback(commands,live,bases){
 const [feedback,setFeedback]=useState(null);
 useEffect(()=>{
  if(live.modules.commands?.phase!=='ready')return;
  const online=new Set(Object.entries(targets).filter(([id])=>live.linked&&(id.startsWith('n')?live.telemetry[id]?.state==='online':bases?.[targets[id]]?.stm==='online'&&(id==='a'||bases.baseB.ble==='online'))).map(([,target])=>target));
  setFeedback(previous=>updateCommandFeedback(previous,commands,Date.now(),online));
 },[commands,live.linked,live.telemetry,live.modules.commands?.phase,bases]);
 return feedback||{};
}
