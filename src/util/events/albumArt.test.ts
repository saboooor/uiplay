import { expect, it, vi } from 'vite-plus/test';
import { readFile } from '@tauri-apps/plugin-fs';
import { execute, regex } from './albumArt';
import type { UiPlayStoreType } from '../types';

vi.mock('@tauri-apps/plugin-fs', () => ({
  readFile: vi.fn(),
  BaseDirectory: { Config: 1 },
}));

it.each([
  { bytes: [0xff, 0xd8, 0xff, 0xe0], url: 'data:image/jpeg;base64,/9j/4A==' },
  { bytes: [0x89, 0x50, 0x4e, 0x47], url: 'data:image/png;base64,iVBORw==' },
])('uses the cover media type for $url', async ({ bytes, url }) => {
  const store: UiPlayStoreType = {
    Settings: { Name: 'Test', Provider: 'uxplay' },
    Devices: [],
  };
  vi.mocked(readFile).mockResolvedValueOnce(new Uint8Array(bytes));
  await execute('coverart size 4'.match(regex)!, store);
  expect(store.NowPlaying?.AlbumArt).toBe(url);
});
