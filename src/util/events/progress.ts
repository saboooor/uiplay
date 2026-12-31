import { getSession } from '../session';
import { UiPlayStoreType } from '../types';

export const regex =
  /audio progress \(min:sec\):\s*(\d+:\d{1,2});\s*remaining:\s*(\d+:\d{1,2});\s*track length\s*(\d+:\d{1,2})\s*$/;

export function execute(match: RegExpMatchArray, UiPlayStore: UiPlayStoreType) {
  if (getSession(UiPlayStore).deviceId === null) return;
  const times = match.slice(1).map((time) => time.split(':').map(Number));
  if (
    times.some(
      ([min, sec]) => sec >= 60 || !Number.isSafeInteger(min * 60 + sec)
    )
  ) {
    return;
  }

  const [progress, remaining, length] = times;
  const duration = length[0] * 60 + length[1];
  if (
    duration > 0 &&
    (progress[0] * 60 + progress[1] > duration ||
      remaining[0] * 60 + remaining[1] > duration)
  ) {
    return;
  }

  if (!UiPlayStore.NowPlaying) UiPlayStore.NowPlaying = {};
  UiPlayStore.NowPlaying.Progress = {
    min: progress[0],
    sec: progress[1],
  };
  UiPlayStore.NowPlaying.Remaining = {
    min: remaining[0],
    sec: remaining[1],
  };
  UiPlayStore.NowPlaying.Length = {
    min: length[0],
    sec: length[1],
  };
}
