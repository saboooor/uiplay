import { detachDevice, getSession, setSender } from '../session';
import type { UiPlayStoreType } from '../types';

export const regex = /Connection closed for socket (.*)/;
export function execute(match: RegExpMatchArray, UiPlayStore: UiPlayStoreType) {
  const Socket = match[1];
  if (UiPlayStore.Socket === Socket) UiPlayStore.Socket = undefined;

  const device = UiPlayStore.Devices.find((d) => d.Socket === Socket);
  if (!device) return;
  detachDevice(device);
  if (getSession(UiPlayStore).deviceId === device.DeviceID) {
    setSender(UiPlayStore, null);
  }
}
