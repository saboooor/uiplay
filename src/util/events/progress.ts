import { UiPlayStoreType } from '../types';

const minSecRegex = /(-?\d+):(\d+)/g;

export const regex = /audio progress (.*)/;
export function execute(match: RegExpMatchArray, UiPlayStore: UiPlayStoreType) {
  const times = Array.from(match[0].matchAll(minSecRegex), (time) =>
    time.slice(1).map(Number)
  );
  if (
    times.length !== 3 ||
    times.some(
      ([min, sec]) =>
        min < 0 || sec >= 60 || !Number.isSafeInteger(min * 60 + sec)
    )
  ) {
    return;
  }

  const [progress, remaining, length] = times;
  const duration = length[0] * 60 + length[1];
  if (duration > 0 && progress[0] * 60 + progress[1] > duration) return;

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
