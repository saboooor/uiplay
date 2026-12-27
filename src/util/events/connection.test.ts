import { beforeEach, expect, it, vi } from 'vite-plus/test';
import { readFile } from '@tauri-apps/plugin-fs';
import { cache, listenToUxPlayOutput } from '../listen';
import type { UiPlayStoreType } from '../types';
import * as albumArt from './albumArt';

vi.mock('@tauri-apps/plugin-fs', () => ({
  readFile: vi.fn(),
  BaseDirectory: { Config: 1 },
}));

let store: UiPlayStoreType;
beforeEach(() => {
  cache.DeviceID = '';
  cache.lastArt = null;
  store = { Settings: { Name: 'Test', Provider: 'uxplay' }, Devices: [] };
});

function receive(payload: string) {
  listenToUxPlayOutput({ event: 'uxplay-output', id: 1, payload }, store);
}

function connect(device: string, socket: number) {
  receive(`Accepted IPv4 client on socket ${socket}, port 4000`);
  receive(`connection request from Phone with deviceID = ${device}`);
  receive('Client identified as User-Agent: AirPlay');
}

function cover() {
  return albumArt.execute('coverart size 1'.match(albumArt.regex)!, store);
}

it.each(['on', 'for'])(
  'clears only the sender closed %s its socket',
  (word) => {
    connect('one', 4);
    store.NowPlaying = { Title: 'First' };
    connect('two', 6);
    expect(store.NowPlaying).toBeUndefined();
    store.NowPlaying = { Title: 'Second' };
    receive(`Connection closed ${word} socket 4\r`);
    expect(store.Devices[0].Connected).toBe(false);
    expect(store.NowPlaying?.Title).toBe('Second');
    expect(store.Socket).toBe('6');
    receive(`Connection closed ${word} socket 6`);
    expect(store.Devices[1].Connected).toBe(false);
    expect(store.Socket).toBeUndefined();
    expect(store.NowPlaying).toBeUndefined();
  }
);

function pendingRead() {
  let finish!: (data: Uint8Array<ArrayBuffer>) => void;
  const read = new Promise<Uint8Array<ArrayBuffer>>((resolve) => {
    finish = resolve;
  });
  vi.mocked(readFile).mockReturnValueOnce(read);
  return finish;
}

it('ignores late artwork even if the same phone reconnects', async () => {
  connect('one', 4);
  const finish = pendingRead();
  const pending = cover();
  receive('Connection closed on socket 4');
  connect('one', 4);
  finish(new Uint8Array([1]));
  await pending;
  expect(store.NowPlaying).toBeUndefined();
  expect(store.Devices).toHaveLength(1);
});

it('keeps the newest cover when file reads finish out of order', async () => {
  const finish = pendingRead();
  vi.mocked(readFile).mockResolvedValueOnce(new Uint8Array([2]));
  const pending = cover();
  await cover();
  finish(new Uint8Array([1]));
  await pending;
  expect(store.NowPlaying?.AlbumArt).toMatch(/;base64,Ag==$/);
});
