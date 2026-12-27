import { readFile, BaseDirectory } from '@tauri-apps/plugin-fs';
import { cache } from '../listen';
import { UiPlayStoreType } from '../types';

export const regex = /coverart size (.*)/;
export async function execute(
  match: RegExpMatchArray,
  UiPlayStore: UiPlayStoreType
) {
  try {
    const albumArt = await readFile('uiplay/albumart.png', {
      baseDir: BaseDirectory.Config,
    });

    // Deduplicate: Only upload if the art is different from the last one we processed
    const isNewArt =
      !cache.lastArt ||
      cache.lastArt.length !== albumArt.length ||
      albumArt.some((byte, i) => byte !== cache.lastArt![i]);

    if (!isNewArt) return;
    cache.lastArt = albumArt;

    let binaryAlbumArt = '';
    for (let offset = 0; offset < albumArt.length; offset += 0x8000) {
      binaryAlbumArt += String.fromCharCode(
        ...albumArt.subarray(offset, offset + 0x8000)
      );
    }
    const base64AlbumArt = btoa(binaryAlbumArt);
    const jpeg =
      albumArt[0] === 0xff && albumArt[1] === 0xd8 && albumArt[2] === 0xff;

    if (!UiPlayStore.NowPlaying) UiPlayStore.NowPlaying = {};
    UiPlayStore.NowPlaying.AlbumArt = `data:image/${jpeg ? 'jpeg' : 'png'};base64,${base64AlbumArt}`;
  } catch (error) {
    console.error('Failed to read album art:', error);
  }
}
