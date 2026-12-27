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
import { FitAddon } from '@xterm/addon-fit';
import { SearchAddon } from '@xterm/addon-search';
import { WebLinksAddon } from '@xterm/addon-web-links';
import { Terminal } from '@xterm/xterm';
import '@xterm/xterm/css/xterm.css';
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

    // get current css variable since xterm doesn't support variables directly
    const fgColor =
      getComputedStyle(document.documentElement)
        .getPropertyValue('--color-lum-text')
        .trim() || '#ffffff';
    const term = new Terminal({
      cursorBlink: true,
      macOptionIsMeta: true,
      scrollback: 1000,
      theme: {
        background: '#00000000',
        foreground: fgColor,
      },
    });
    const fitAddon = new FitAddon();

    term.loadAddon(fitAddon);
    term.loadAddon(new WebLinksAddon());
    term.loadAddon(new SearchAddon());
    term.open(container);

    const resizeObserver = new ResizeObserver(() => fitAddon.fit());
    resizeObserver.observe(container);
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
        term.write(event.payload + '\r\n');
        listenToUxPlayOutput(event, UiPlayStore);
      }),
      listen<string>('app-output', (event) => {
        if (disposed) return;
        term.write(event.payload + '\r\n');
      }),
    ].map((subscription) =>
      subscription.catch((error: unknown) => {
        console.error('Failed to listen for receiver events', error);
      })
    );

    cleanup(() => {
      disposed = true;
      resizeObserver.disconnect();
      term.dispose();
      for (const subscription of subscriptions) {
        void subscription
          .then((unlisten) => unlisten?.())
          .catch((error: unknown) =>
            console.error('Failed to remove listener', error)
          );
      }
    });
  });

  const artwork = UiPlayStore.NowPlaying?.AlbumArt;
  return (
    <>
      <Nav />

      <div
        aria-hidden="true"
        class={{
          'rounded-lum-2 fixed inset-0 -z-10 h-full w-full motion-safe:transition-opacity motion-safe:duration-10000': true,
          'opacity-0': !artwork,
          'opacity-20 blur-[5vmax] saturate-200': !!artwork,
        }}
      >
        {artwork &&
          [
            'top-0 right-0 -translate-x-1/3 -translate-y-1/3',
            'top-0 left-0 translate-x-1/3 translate-y-1/3',
            'bottom-0 left-0 -translate-x-1/3 -translate-y-1/3',
            'right-0 bottom-0 translate-x-1/3 translate-y-1/3',
          ].map((position) => (
            <img
              key={position}
              class={[
                'motion-safe:anim-duration-40000 motion-safe:odd:direction-reverse absolute h-[50vmax] w-[50vmax] scale-150 rounded-xl object-cover motion-safe:animate-spin',
                position,
              ]}
              src={artwork}
              alt="Album Art"
              width={1024}
              height={1024}
            />
          ))}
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
