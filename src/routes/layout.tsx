import {
  component$,
  createContextId,
  isBrowser,
  Signal,
  Slot,
  useContextProvider,
  useSignal,
  useStore,
  useVisibleTask$,
} from '@qwik.dev/core';
import { listen } from '@tauri-apps/api/event';
import { invoke, isTauri } from '@tauri-apps/api/core';
import Nav from '~/components/Nav';
import { listenToUxPlayOutput } from '~/util/listen';
import { UiPlayStoreType } from '~/util/types';

export const UiPlayStoreContext =
  createContextId<UiPlayStoreType>('UiPlayStoreContext');
export const TerminalRefContext =
  createContextId<Signal<HTMLDivElement>>('TerminalRefContext');
export default component$(() => {
  const UiPlayStore = useStore<UiPlayStoreType>({
    Settings: {
      Name: 'UiPlay',
      Provider: 'shairport',
    },
    Devices: [],
  });
  useContextProvider(UiPlayStoreContext, UiPlayStore);

  const terminalRef = useSignal<HTMLDivElement>();
  useContextProvider(TerminalRefContext, terminalRef);

  // eslint-disable-next-line qwik/no-use-visible-task
  useVisibleTask$(({ cleanup }) => {
    const container = terminalRef.value;
    if (!isBrowser || !container || !isTauri()) return;
    UiPlayStore.Desktop = true;

    let disposed = false;
    void invoke<UiPlayStoreType['Settings']>('get_settings')
      .then((settings) => {
        if (!disposed) UiPlayStore.Settings = settings;
      })
      .catch((error: unknown) =>
        console.error('Failed to load settings', error)
      );

    // Subscribe immediately so a slow terminal download cannot delay metadata.
    let terminal:
      | ReturnType<typeof import('~/util/terminal').openTerminal>
      | undefined;
    let pending: string[] | undefined = [];
    const write = (line: string) => {
      if (terminal) terminal.write(line);
      else if (pending) {
        pending.push(line);
        if (pending.length > 1000) pending.shift();
      }
    };
    void import('~/util/terminal')
      .then(({ openTerminal }) => {
        if (disposed) return;
        terminal = openTerminal(container);
        pending?.forEach(terminal.write);
        pending = undefined;
      })
      .catch((error: unknown) => {
        pending = undefined;
        console.error('Failed to open terminal', error);
      });

    const subscriptions = [
      ...['Title', 'Artist', 'Album', 'Genre'].map((eventName) =>
        listen<string>(eventName, (event) => {
          if (disposed) return;
          UiPlayStore.NowPlaying = {
            ...UiPlayStore.NowPlaying,
            [eventName]: event.payload,
          };
        })
      ),
      listen<string>('uxplay-output', (event) => {
        if (disposed) return;
        write(event.payload);
        listenToUxPlayOutput(event, UiPlayStore);
      }),
      listen<string>('app-output', (event) => {
        if (disposed) return;
        write(event.payload);
      }),
    ].map((subscription) =>
      subscription.catch((error: unknown) => {
        console.error('Failed to listen for receiver events', error);
      })
    );

    cleanup(() => {
      disposed = true;
      terminal?.dispose();
      for (const subscription of subscriptions) {
        void subscription
          .then((unlisten) => unlisten?.())
          .catch((error: unknown) =>
            console.error('Failed to remove listener', error)
          );
      }
    });
  });

  return (
    <>
      <Nav />

      <div
        class={{
          'rounded-lum-2 fixed inset-0 -z-10 h-full w-full blur-[5vmax] saturate-200 transition-opacity duration-10000': true,
          'opacity-0': !UiPlayStore.NowPlaying?.AlbumArt,
          'opacity-20': UiPlayStore.NowPlaying?.AlbumArt,
        }}
      >
        <img
          class="animate-spin-cc anim-duration-40000 absolute top-0 right-0 h-[50vmax] w-[50vmax] -translate-x-1/3 -translate-y-1/3 scale-150 rounded-xl object-cover"
          src={UiPlayStore?.NowPlaying?.AlbumArt}
          alt={UiPlayStore?.NowPlaying?.Album}

          width={1024}
          height={1024}
        />
        <img
          class="anim-duration-40000 absolute top-0 left-0 h-[50vmax] w-[50vmax] translate-x-1/3 translate-y-1/3 scale-150 animate-spin rounded-xl object-cover"
          src={UiPlayStore?.NowPlaying?.AlbumArt}
          alt={UiPlayStore?.NowPlaying?.Album}

          width={1024}
          height={1024}
        />
        <img
          class="animate-spin-cc anim-duration-40000 absolute bottom-0 left-0 h-[50vmax] w-[50vmax] -translate-x-1/3 -translate-y-1/3 scale-150 rounded-xl object-cover"
          src={UiPlayStore?.NowPlaying?.AlbumArt}
          alt={UiPlayStore?.NowPlaying?.Album}

          width={1024}
          height={1024}
        />
        <img
          class="anim-duration-40000 absolute right-0 bottom-0 h-[50vmax] w-[50vmax] translate-x-1/3 translate-y-1/3 scale-150 animate-spin rounded-xl object-cover"
          src={UiPlayStore?.NowPlaying?.AlbumArt}
          alt={UiPlayStore?.NowPlaying?.Album}

          width={1024}
          height={1024}
        />
      </div>

      <main class="flex min-h-screen flex-col justify-center px-16 lg:mx-[10vw]">
        <Slot />
      </main>

      <div
        id="terminal-container"
        class={{
          'lum-bg-bg rounded-lum absolute inset-24 p-4 backdrop-blur-lg transition-all duration-300': true,
          'pointer-events-none -mt-2 opacity-0': !UiPlayStore.TerminalOpen,
        }}
      >
        <div ref={terminalRef} class="h-full w-full overflow-hidden" />
      </div>
    </>
  );
});
