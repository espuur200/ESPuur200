// The page around the program: its canvas, its keys and its clock.
// Everything else is the core, in espuur200.wasm (web_hal.c).
import createESPuur200 from './espuur200.mjs';
import { makeKeyboard } from './keyboard.js';

const SHIFT = 1, CTRL = 2, ALT = 4;         // E200_MOD_*
const TICK_MS = 50;                         // timers, when no key comes
const canvas = document.getElementById('screen');
const status = document.getElementById('status');
const ctx = canvas.getContext('2d', { alpha: false });
const main = document.querySelector('main');
const board = document.getElementById('board');
const FULL_WIDTH = 600;                     // room for the ESPuur200's own keyboard
const low = matchMedia('(orientation: landscape) and (max-height: 499px)'); // a phone on its side

const LOWEST_KEY = 22;
const KEY = 24;                             // with the whole of a phone's screen to share
const AROUND = 26;                          // the margins above, between and below
const over = (key) => window.innerHeight - AROUND - 6 * (key + 3); // what six rows leave

// A phone on its side with the browser's toolbar hidden (or opened from the
// Home Screen): the window has the phone's whole height, or all of it but the
// strip at the bottom. The Palmtop's panel must stay readable there.
const whole = () => low.matches && over(KEY) >= 0.7 * 272 &&
  window.innerHeight >= 0.93 * Math.min(screen.width, screen.height);

// The Palmtop's panel; the CoreS3-SE's where that would be too small to
// read; and on a phone on its side under a toolbar the HP 200LX's, which
// leaves room for the keyboard. ?display= keeps to one.
const asked = new URLSearchParams(location.search).get('display');
const wide = () => document.documentElement.clientWidth >= FULL_WIDTH;
const panel = () => asked || (!wide() ? '320x240' : low.matches && !whole() ? '640x200' : '792x272');
let display = panel();

// Show the panel at a whole number of the screen's own pixels for each of
// its own where it fits, so that every dot is alike; else as large as fits.
// On a phone on its side, the screen takes the upper half of the window and
// the keyboard the lower; with no toolbar, the screen takes what the keys
// leave. A whole number there only if it costs little: the step below can be
// a third smaller.
function fit() {
  const dpr = window.devicePixelRatio || 1;
  const style = getComputedStyle(main);
  const tall = window.innerHeight;
  let room = main.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight) - 20;
  const shared = low.matches && !board.hidden;
  if (shared) {
    const height = whole() ? over(KEY) : Math.min(tall / 2 - 6, over(LOWEST_KEY));
    room = Math.min(room, height * canvas.width / canvas.height);
  }
  const exact = room * dpr / canvas.width;
  const times = Math.min(Math.floor(exact), Math.round(2 * dpr));
  const even = times >= 1 && (!(shared || whole()) || times >= 0.9 * exact);
  const width = even ? times * canvas.width / dpr : room;
  canvas.style.imageRendering = even ? '' : 'auto'; // smoothed, or the dots differ or go missing
  canvas.style.width = `${width}px`;
  const height = width * canvas.height / canvas.width;
  canvas.style.height = `${height}px`;
  // Six rows and their gaps in what is left under the screen.
  if (shared) board.style.setProperty('--row', `${Math.max(LOWEST_KEY, (tall - height - AROUND) / 6 - 3)}px`);
  else board.style.removeProperty('--row');
}

const module = await createESPuur200({
  locateFile: (file, folder) => folder + file + new URL(import.meta.url).search, // this version's
  show(px, w, h) {
    if (canvas.width !== w || canvas.height !== h) {
      canvas.width = w;
      canvas.height = h;
      fit();
    }
    const pixels = new Uint8ClampedArray(module.HEAPU8.buffer, px, w * h * 4);
    ctx.putImageData(new ImageData(new Uint8ClampedArray(pixels), w, h), 0, 0);
  },
}).catch((e) => {
  status.textContent = `This browser could not start the program (${e.message}).`;
  throw e;
});

const call = (name, types, args) => module.ccall(name, 'number', types, args);

function step() {
  if (!call('web_step', [], [])) {
    clearInterval(timer);
    status.textContent = 'The program stopped. Reload the page to start it again.';
  }
}

function press(key, code = '', mods = 0) {
  const taken = call('web_key', ['string', 'string', 'number'], [key, code, mods]);
  if (taken) step();
  return taken;
}

function menu() {
  call('web_menu', [], []);
  step();
}

if (!call('web_start', ['string', 'string'], [display, '/notes/Welcome.md'])) {
  status.textContent = `Cannot start on a ${display} screen.`;
  throw new Error('web_start');
}
const setFull = makeKeyboard(document.getElementById('keys'), board, { press, menu, changed: fit });

// The window has another size, or the phone was turned. The panel follows
// when that has settled; the program goes on where it was.
let settling = 0;
function resized() {
  setFull(wide());
  fit();
  clearTimeout(settling);
  settling = setTimeout(() => {
    if (panel() === display) return;
    if (call('web_resize', ['string'], [panel()])) display = panel();
  }, 250);
}
resized();
window.addEventListener('resize', resized);
const timer = setInterval(step, TICK_MS);

let altAlone = false;                       // Alt is down, and no key since
window.addEventListener('keydown', (e) => {
  if (!e.repeat) altAlone = e.key === 'Alt' && !e.ctrlKey && !e.shiftKey && !e.metaKey;
  if (e.key === 'Alt') return e.preventDefault();
  if (e.metaKey || e.isComposing || e.key === 'Process') return;
  let mods = (e.shiftKey ? SHIFT : 0) | (e.ctrlKey ? CTRL : 0) | (e.altKey ? ALT : 0);
  // AltGr types characters; Windows reports it as Ctrl+Alt.
  if (e.getModifierState('AltGraph') && [...e.key].length === 1) mods = 0;
  if (press(e.key, e.code, mods)) e.preventDefault();
});
window.addEventListener('keyup', (e) => {
  if (e.key !== 'Alt') return;
  e.preventDefault();
  if (altAlone) menu();
  altAlone = false;
});
window.addEventListener('blur', () => { altAlone = false; });

canvas.addEventListener('pointerdown', (e) => {
  const r = canvas.getBoundingClientRect();
  const x = Math.floor((e.clientX - r.left) * canvas.width / r.width);
  const y = Math.floor((e.clientY - r.top) * canvas.height / r.height);
  call('web_pointer', ['number', 'number'], [x, y]);
  step();
});

// The conversion dictionary comes after the start; until then, kana only.
async function loadDict() {
  status.textContent = 'Loading the Japanese dictionary…';
  const reply = await fetch('dict.bin.gz');
  if (!reply.ok) throw new Error(`HTTP ${reply.status}`);
  let bytes = new Uint8Array(await reply.arrayBuffer());
  if (bytes[0] === 0x1f && bytes[1] === 0x8b) {  // unless the server unpacked it already
    const plain = new Blob([bytes]).stream().pipeThrough(new DecompressionStream('gzip'));
    bytes = new Uint8Array(await new Response(plain).arrayBuffer());
  }
  module.FS.writeFile('/dict.bin', bytes, { canOwn: true });
  while (!call('web_add_dict', [], [])) await new Promise((done) => setTimeout(done, 300));
  status.textContent = '';
}
loadDict().catch((e) => {
  status.textContent = `Japanese input gives kana only: no dictionary (${e.message}).`;
});
