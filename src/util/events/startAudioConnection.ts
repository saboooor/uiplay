import { currentDevice } from '../session';
import { UiPlayStoreType } from '../types';

export const regex = /start audio connection, format (.*)/;
export function execute(match: RegExpMatchArray, UiPlayStore: UiPlayStoreType) {
  const Format = match[1];

  const device = currentDevice(UiPlayStore);
  if (!device) return;

  device.Audio = {
    Format,
  };
}
