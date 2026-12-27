import { FitAddon } from '@xterm/addon-fit';
import { WebLinksAddon } from '@xterm/addon-web-links';
import { Terminal } from '@xterm/xterm';
import '@xterm/xterm/css/xterm.css';

export function openTerminal(container: HTMLDivElement) {
  // xterm needs the resolved color rather than the CSS variable.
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
  term.open(container);

  const resizeObserver = new ResizeObserver(() => fitAddon.fit());
  resizeObserver.observe(container);
  return {
    write: (line: string) => term.write(line + '\r\n'),
    dispose() {
      resizeObserver.disconnect();
      term.dispose();
    },
  };
}
