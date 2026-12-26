import { expect, it } from 'vite-plus/test';
import { listenToUxPlayOutput } from '../listen';
import type { UiPlayStoreType } from '../types';

function receive(store: UiPlayStoreType, payload: string) {
  listenToUxPlayOutput({ event: 'uxplay-output', id: 1, payload }, store);
}

function createStore(): UiPlayStoreType {
  return { Settings: { Name: 'Test', Provider: 'uxplay' }, Devices: [] };
}

it('keeps the track details when parsing a complete progress line', () => {
  const store = createStore();
  store.NowPlaying = { Title: 'Test' };
  receive(
    store,
    'audio progress (min:sec): 106:01; remaining:   0:59; track length 107:00\r'
  );
  expect(store.NowPlaying).toEqual({
    Title: 'Test',
    Progress: { min: 106, sec: 1 },
    Remaining: { min: 0, sec: 59 },
    Length: { min: 107, sec: 0 },
  });
});

it.each([
  '',
  '0:04; remaining: 0:56',
  '1:04; remaining: 0:00; track length 1:00',
  '0:04; remaining: 0:60; track length 1:04',
  '-0:04; remaining: 0:56; track length 1:00',
  '0:03.5; remaining: 0:57; track length 1:00',
  '0:04; remaining: 0:56; track length 1:00x',
  '0:04; remaining: 1:56; track length 1:00',
  '0:04; remaining: 0:56; track length 1:00; 2:00',
  '99999999999999999999:01; remaining: 0:00; track length 1:00',
  '-1:00; remaining: 1:00; track length 2:00',
])('ignores malformed progress without changing the track (%s)', (suffix) => {
  const store = createStore();
  const line = 'audio progress (min:sec): ' + suffix;
  receive(store, line);
  expect(store.NowPlaying).toBeUndefined();

  receive(
    store,
    'audio progress (min:sec): 0:02; remaining: 0:58; track length 1:00'
  );
  const previous = structuredClone(store.NowPlaying);
  receive(store, line);
  expect(store.NowPlaying).toEqual(previous);
});

it('retains elapsed time when the stream duration is unknown', () => {
  const store = createStore();
  receive(
    store,
    'audio progress (min:sec): 0:04; remaining: 0:00; track length 0:00'
  );
  expect(store.NowPlaying?.Progress).toEqual({ min: 0, sec: 4 });
  expect(store.NowPlaying?.Length).toEqual({ min: 0, sec: 0 });
});
