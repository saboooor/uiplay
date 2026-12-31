import { currentDevice } from '../session';
import { UiPlayStoreType } from '../types';

export const regex = /Client identified as User-Agent: (.*)/;
export function execute(match: RegExpMatchArray, UiPlayStore: UiPlayStoreType) {
  const UserAgent = match[1];

  const device = currentDevice(UiPlayStore);
  if (!device) return;
  device.UserAgent = UserAgent;
  device.Connected = true;
}
