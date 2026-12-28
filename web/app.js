// The page around the program: its canvas, its keys and its clock.
// Everything else is the core, in espuur200.wasm (web_hal.c).
import createESPuur200 from './espuur200.mjs';

const SHIFT = 1, CTRL = 2, ALT = 4;         // E200_MOD_*
const TICK_MS = 50;                         // timers, when no key comes
const canvas = document.getElementById('screen');
const status = document.getElementById('status');
const ctx = canvas.getContext('2d', { alpha: false });
// The Palmtop's panel, or the CoreS3-SE's where that would be too small to read.
const display = new URLSearchParams(location.search).get('display') ||
  (document.documentElement.clientWidth < 600 ? '320x240' : '792x272');

// Show the panel at a whole number of the screen's own pixels for each of
// its own where it fits, so that every dot is alike; else as wide as fits.
function fit() {
  const dpr = window.devicePixelRatio || 1;
  const room = document.querySelector('main').clientWidth - 52;
  const times = Math.min(Math.floor(room * dpr / canvas.width), Math.round(2 * dpr));
  const width = times >= 1 ? times * canvas.width / dpr : room;
  canvas.style.imageRendering = times >= 1 ? '' : 'auto'; // made smaller: smoothed, or dots go missing
  canvas.style.width = `${width}px`;
  canvas.style.height = `${width * canvas.height / canvas.width}px`;
}

const module = await createESPuur200({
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
fit();
window.addEventListener('resize', fit);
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

// Buttons for the keys a keyboard may lack or the system may keep.
const buttons = [['Esc', () => press('Escape')], ['Menu', menu], ['Apps', () => press('F20')],
  ['かな', () => press('KanaMode')],
  ...Array.from({ length: 10 }, (_, i) => [`F${i + 1}`, () => press(`F${i + 1}`)])];
for (const [label, action] of buttons) {
  const b = document.createElement('button');
  b.type = 'button';
  b.textContent = label;
  b.tabIndex = -1;                          // Tab, Space and Enter belong to the program
  b.addEventListener('pointerdown', (e) => e.preventDefault()); // keep the focus off it
  b.addEventListener('click', action);
  document.getElementById('keys').append(b);
}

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
