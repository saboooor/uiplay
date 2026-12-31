import { expect, it } from 'vite-plus/test';
import { listenToUxPlayOutput } from '../listen';
import type { UiPlayStoreType } from '../types';
import { getSession, updateMetadata } from '../session';

function receiver() {
  const store: UiPlayStoreType = {
    Settings: { Name: 'Test', Provider: 'uxplay' },
    Devices: [],
  };
  const receive = (payload: string) =>
    listenToUxPlayOutput({ event: 'uxplay-output', id: 1, payload }, store);
  const connect = (socket: number, id: string, name = id) => {
    receive(`Accepted IPv4 client on socket ${socket}`);
    receive(`connection request from ${name} with deviceID = ${id}`);
    receive(`Client identified as User-Agent: Test ${id}`);
  };
  const close = (socket: number) =>
    receive(`Connection closed for socket ${socket}`);
  const progress = () =>
    receive(
      'audio progress (min:sec): 0:04; remaining: 0:56; track length 1:00'
    );
  return { store, receive, connect, close, progress };
}

it('returns to idle after the active sender disconnects and ignores late updates', () => {
  const { store, receive, connect, close, progress } = receiver();
  connect(1, 'A');
  receive('start audio connection, format Test');
  store.NowPlaying = { Title: 'First', Artist: 'A' };
  progress();
  close(1);
  expect(store.NowPlaying).toBeUndefined();
  expect(store.Socket).toBeUndefined();

  progress();
  receive('Client identified as User-Agent: Delayed');
  receive('start audio connection, format Delayed');
  expect(store.NowPlaying).toBeUndefined();
  expect(store.Devices[0].Connected).toBe(false);
  expect(store.Devices[0].Audio).toBeUndefined();
  expect(store.Devices[0].Socket).toBeUndefined();

  connect(2, 'A', 'Renamed');
  progress();
  expect(store.Devices).toHaveLength(1);
  expect(store.Devices[0]).toMatchObject({
    DeviceName: 'Renamed',
    Socket: '2',
    Connected: true,
  });
  expect(store.NowPlaying?.Progress).toEqual({ min: 0, sec: 4 });
  expect(store.NowPlaying?.Title).toBeUndefined();
});

it('does not carry a previous sender’s metadata into the next session', () => {
  const { store, connect, close, progress } = receiver();
  connect(1, 'A');
  store.NowPlaying = { Title: 'First', Album: 'Old' };
  progress();
  connect(2, 'B');
  expect(store.NowPlaying).toBeUndefined();

  store.NowPlaying = { Title: 'Second' };
  close(1);
  expect(store.NowPlaying).toEqual({ Title: 'Second' });
  expect(store.Devices[1].Connected).toBe(true);
  expect(store.Socket).toBe('2');
  close(2);
  expect(store.NowPlaying).toBeUndefined();
});

it('keeps playback during repeated requests and unrelated socket activity', () => {
  const { store, receive, connect, close } = receiver();
  connect(1, 'A');
  store.NowPlaying = { Title: 'First' };
  connect(1, 'A', 'Renamed');
  receive('Accepted IPv4 client on socket 9');
  close(9);
  receive('connection request from Renamed with deviceID = A');
  expect(store.NowPlaying).toEqual({ Title: 'First' });
  expect(store.Devices[0].DeviceName).toBe('Renamed');
  expect(store.Devices[0].Connected).toBe(true);
  close(1);
  expect(store.NowPlaying).toBeUndefined();
});

it('isolates client identification and format events for separate receivers', () => {
  const first = receiver();
  const second = receiver();
  first.connect(1, 'A');
  second.connect(1, 'B');
  first.receive('Client identified as User-Agent: Updated');
  first.receive('start audio connection, format Test');
  expect(first.store.Devices[0].UserAgent).toBe('Updated');
  expect(first.store.Devices[0].Audio?.Format).toBe('Test');
  expect(second.store.Devices[0].UserAgent).toBe('Test B');
  expect(second.store.Devices[0].Audio).toBeUndefined();
});

it('keeps early metadata and invalidates pending work only on sender changes', () => {
  const { store, connect, close } = receiver();
  updateMetadata(store, 'Title', 'Early');
  const first = getSession(store);
  connect(1, 'A');
  connect(2, 'A', 'Renamed');
  close(1);
  expect(store.NowPlaying?.Title).toBe('Early');
  expect(getSession(store)).toBe(first);
  close(2);
  expect(getSession(store)).not.toBe(first);
  updateMetadata(store, 'Title', 'Late');
  expect(store.NowPlaying).toBeUndefined();

  store.Settings.Provider = 'shairport';
  updateMetadata(store, 'Title', 'New provider');
  expect(store.NowPlaying?.Title).toBe('New provider');
});

it('clears the last empty metadata field without hiding independent progress', () => {
  const { store, progress } = receiver();
  updateMetadata(store, 'Album', 'Collection');
  updateMetadata(store, 'Title', '');
  expect(store.NowPlaying?.Album).toBe('Collection');
  updateMetadata(store, 'Album', '   ');
  expect(store.NowPlaying).toBeUndefined();

  progress();
  updateMetadata(store, 'Genre', '');
  expect(store.NowPlaying?.Progress).toEqual({ min: 0, sec: 4 });
});

it('detaches the previous owner when a socket is reused', () => {
  const { store, connect, close } = receiver();
  connect(1, 'A');
  connect(1, 'B');
  expect(store.Devices[0].Socket).toBeUndefined();
  expect(store.Devices[0].Connected).toBe(false);
  expect(store.Devices[1].Connected).toBe(true);
  store.NowPlaying = { Title: 'Replacement' };
  close(1);
  expect(store.NowPlaying).toBeUndefined();
  expect(store.Devices[1].Connected).toBe(false);
});
