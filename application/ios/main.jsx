import React, { useCallback, useRef } from 'react';
import { createRoot } from 'react-dom/client';
import { SessionGate } from './SessionGate';
import RealApp from './RealApp';
import { AppearanceProvider } from './Appearance';
import { useFirebaseDevices } from './useFirebaseDevices';
import { useNativeIncidentAlerts } from './nativeIncidentAlerts';
import './real.css';
import './interface.css';
import './refinement.css';
import './readability.css';
import './v5.css';
import './appearance.css';

function AuthenticatedApp({ live }) {
  useNativeIncidentAlerts(live);
  const context = useRef(null);
  context.current = {
  mode:'real',user:live.user,linked:live.linked,devices:live.rawDevices,now:live.now,
  delivery:live.modules.notificationSystem?.data?.delivery,
 };
  const getContext = useCallback(() => context.current, []);
  return <RealApp live={live} getContext={getContext}/>;
}

function Root() {
  const live = useFirebaseDevices();
  return <SessionGate live={live}><AuthenticatedApp key={live.user?.uid} live={live}/></SessionGate>;
}

createRoot(document.getElementById('root')).render(<AppearanceProvider><Root/></AppearanceProvider>);
