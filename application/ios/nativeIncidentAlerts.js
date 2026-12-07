import { useEffect, useEffectEvent, useRef, useState } from 'react';
import { Capacitor } from '@capacitor/core';
import { LocalNotifications } from '@capacitor/local-notifications';
import { CATEGORIES, SEVERITIES } from './notificationCatalog.js';

const nativeIOS = Capacitor.getPlatform() === 'ios';

export function collectIncidentNotices(incidents, session, now) {
  const baseline = !session;
  const current = session ?? { seen: new Set(), since: now };
  const notifications = [];

  for (const [key, incident] of Object.entries(incidents ?? {})) {
    const sequence = /^incident_([1-9]\d*)$/.exec(key);
    const id = Number(sequence?.[1]);
    if (!Number.isInteger(id) || id > 2147483647 || current.seen.has(key)) continue;
    current.seen.add(key);

    if (baseline || incident?.status !== 'active' || !Number.isFinite(incident.createdAt)
        || incident.createdAt < current.since || !Object.hasOwn(CATEGORIES, incident.key)) continue;
    const category = CATEGORIES[incident.key];
    notifications.push({
      id,
      title: category.name,
      body: 'Nivel de alerta: ' + SEVERITIES[category.severity],
      sound: 'default',
    });
  }

  return { current, notifications };
}

async function askPermission() {
  const { display } = await LocalNotifications.checkPermissions();
  if (display === 'prompt') await LocalNotifications.requestPermissions();
}

export function useNativeIncidentAlerts(live) {
  const tracker = useRef(null);
  const permission = useRef(null);
  const [visible, setVisible] = useState(() => nativeIOS && !document.hidden);
  const system = live.modules.notificationSystem;
  const ready = live.linked && system?.phase === 'ready';
  const incidents = system?.data?.incidents;
  const readNow = useEffectEvent(() => live.now);

  useEffect(() => {
    if (!nativeIOS) return;
    function updateVisibility() {
      if (document.hidden) tracker.current = null;
      setVisible(!document.hidden);
    }
    document.addEventListener('visibilitychange', updateVisibility);
    return () => {
      tracker.current = null;
      document.removeEventListener('visibilitychange', updateVisibility);
    };
  }, []);

  useEffect(() => {
    if (!nativeIOS || !visible || !ready) {
      tracker.current = null;
      return;
    }

    const { current, notifications } = collectIncidentNotices(incidents, tracker.current, readNow());
    tracker.current = current;
    permission.current ??= askPermission().catch(() => console.warn('FMR: no se pudo solicitar el permiso de avisos de iOS.'));
    if (!notifications.length) return;

    async function deliver() {
      await permission.current;
      if ((await LocalNotifications.checkPermissions()).display !== 'granted'
          || tracker.current !== current || document.hidden) return;
      await LocalNotifications.schedule({ notifications });
    }
    void deliver().catch(() => console.warn('FMR: iOS no pudo mostrar el aviso.'));
  }, [incidents, ready, visible]);
}
