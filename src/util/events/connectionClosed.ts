import { cache, clearPlayback } from '../listen';
import { UiPlayStoreType } from '../types';

export const regex = /Connection closed (?:on|for) socket (\S+)\s*$/;
export function execute(match: RegExpMatchArray, UiPlayStore: UiPlayStoreType) {
  const Socket = match[1];
  if (UiPlayStore.Socket === Socket) UiPlayStore.Socket = undefined;

  const device = UiPlayStore.Devices.find((d) => d.Socket === Socket);
  if (!device) return;
  device.Socket = undefined;
  device.Connected = false;
  if (cache.DeviceID === device.DeviceID) clearPlayback(UiPlayStore);
}
