import { readFile, BaseDirectory } from '@tauri-apps/plugin-fs';
import { getSession } from '../session';
import { UiPlayStoreType } from '../types';

export const regex = /coverart size (.*)/;
export async function execute(
  match: RegExpMatchArray,
  UiPlayStore: UiPlayStoreType
) {
  const session = getSession(UiPlayStore);
  if (session.deviceId === null) return;
  try {
    const albumArt = await readFile('uiplay/albumart.png', {
      baseDir: BaseDirectory.Config,
    });

    // The sender may have changed while the file was being read.
    if (session !== getSession(UiPlayStore)) return;
    const isNewArt =
      !session.lastArt ||
      session.lastArt.length !== albumArt.length ||
      albumArt.some((byte, i) => byte !== session.lastArt![i]);

    if (!isNewArt) return;
    session.lastArt = albumArt;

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
