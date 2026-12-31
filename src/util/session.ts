import type { UiPlayStoreType } from './types';

type Session = {
  // Events can arrive before the first request. Only null means disconnected.
  deviceId?: string | null;
  lastArt?: Uint8Array;
};

const sessions = new WeakMap<UiPlayStoreType, Session>();

export function getSession(store: UiPlayStoreType) {
  let session = sessions.get(store);
  if (!session) {
    session = {};
    sessions.set(store, session);
  }
  return session;
}

export function setSender(store: UiPlayStoreType, deviceId: string | null) {
  const previous = getSession(store);
  if (previous.deviceId === undefined) {
    previous.deviceId = deviceId;
    return;
  }
  if (previous.deviceId === deviceId) return;
  store.NowPlaying = undefined;
  sessions.set(store, { deviceId });
}

export function currentDevice(store: UiPlayStoreType) {
  const { deviceId } = getSession(store);
  return store.Devices.find((device) => device.DeviceID === deviceId);
}

export function detachDevice(device: UiPlayStoreType['Devices'][number]) {
  device.Socket = undefined;
  device.Connected = false;
  device.Audio = undefined;
}

export const metadataFields = ['Title', 'Artist', 'Album', 'Genre'] as const;

export function updateMetadata(
  store: UiPlayStoreType,
  field: (typeof metadataFields)[number],
  value: string
) {
  if (
    store.Settings.Provider === 'uxplay' &&
    getSession(store).deviceId === null
  ) {
    return;
  }
  const next = {
    ...store.NowPlaying,
    [field]: value.trim() ? value : undefined,
  };
  store.NowPlaying = Object.values(next).some(Boolean) ? next : undefined;
}
