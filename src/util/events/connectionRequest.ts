import { detachDevice, setSender } from '../session';
import type { UiPlayStoreType } from '../types';

export const regex = /connection request from (.*) with deviceID = (.*)/;
export function execute(match: RegExpMatchArray, UiPlayStore: UiPlayStoreType) {
  const DeviceName = match[1];
  const DeviceID = match[2].trim();
  if (!DeviceID) return;
  setSender(UiPlayStore, DeviceID);

  const { Socket, Devices } = UiPlayStore;
  if (Socket) {
    const previous = Devices.find((d) => d.Socket === Socket);
    if (previous && previous.DeviceID !== DeviceID) detachDevice(previous);
  }

  const device = Devices.find((d) => d.DeviceID === DeviceID);
  if (device) {
    if (Socket) device.Socket = Socket;
    device.DeviceName = DeviceName;
  } else {
    Devices.push({ Socket, DeviceName, DeviceID });
  }
}
