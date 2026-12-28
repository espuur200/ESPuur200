// Checks the built demo without a browser: node web/check.mjs [SITE_DIR]
// Starts the program as the page does, presses keys and reads the notes
// it saves. The Japanese part is skipped when the build has no dictionary.
import assert from 'node:assert/strict';
import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { gunzipSync } from 'node:zlib';

const site = resolve(process.argv[2] ?? 'build-web/site');
const { default: create } = await import(pathToFileURL(`${site}/espuur200.mjs`));
let frames = 0, picture = '', size = '';
const m = await create({
  show(px, w, h) {
    frames++;
    size = `${w}x${h}`;
    picture = Buffer.from(m.HEAPU8.subarray(px, px + w * h * 4)).toString('latin1');
  },
});
const call = (name, types = [], args = []) => m.ccall(name, 'number', types, args);
const key = (k, code = '', mods = 0) => {
  const taken = call('web_key', ['string', 'string', 'number'], [k, code, mods]);
  assert.equal(call('web_step'), 1);
  return taken;
};
const type = (s) => { for (const c of s) assert.equal(key(c), 1); };
const note = () => m.FS.readFile('/notes/Welcome.md', { encoding: 'utf8' });
const CTRL = 2, ALT = 4;

// The licences page has the notices that go with what is in the site.
const licences = readFileSync(`${site}/licences.html`, 'utf8');
for (const s of ['The ESPuur200 Authors', 'Xiph.Org', 'Rich Geldreich', 'Num Kadoma', 'COZ', '東雲フォントライセンス',
                 'Emscripten authors', 'Rich Felker', 'Lynn Ochs', 'LLVM Exceptions'])
  assert.ok(licences.includes(s), s);
for (const s of ['Google Inc.', 'Nara Institute', 'ICOT', 'NO WARRANTY'])
  assert.equal(licences.includes(s), existsSync(`${site}/dict.bin.gz`), s);
assert.ok(!/\{\{|\uFFFD/.test(licences));
assert.ok(readFileSync(`${site}/index.html`, 'utf8').includes('licences.html'));

assert.equal(call('web_start', ['string', 'string'], ['nonsense', '/notes/Welcome.md']), 0);
assert.equal(call('web_start', ['string', 'string'], ['792x272', '/notes/Welcome.md']), 1);
assert.ok(frames > 0);
assert.equal(size, '792x272');

// Typing and saving.
key('End', '', CTRL);
type('Hello, web.');
key('F10');
assert.ok(note().endsWith('Hello, web.'), note());

// Keys the browser is to keep.
for (const k of ['Shift', 'Control', 'Dead', 'F11', 'F12', 'Unidentified'])
  assert.equal(key(k), 0, k);

// The apps, by F20 and by Ctrl+Alt+8 (here with a Mac's Option letter).
let before = picture;
assert.equal(key('F20'), 1);
assert.notEqual(picture, before);
key('F20');
before = picture;
assert.equal(key('•', 'Digit8', CTRL | ALT), 1);
assert.notEqual(picture, before);
key('F13');

// Kana before the dictionary has come, and kanji after it.
key('KanaMode');
type('kyou');
key('Enter');
key('F10');
assert.ok(note().endsWith('きょう'), note());
if (existsSync(`${site}/dict.bin.gz`)) {
  type('ha');                                     // open while it arrives
  m.FS.writeFile('/dict.bin', gunzipSync(readFileSync(`${site}/dict.bin.gz`)), { canOwn: true });
  assert.equal(call('web_add_dict'), 1);
  key('Escape');
  key('Escape');
  type('kyouhaiitenkidesu');
  const t0 = performance.now();
  key(' ', 'Space');
  console.log(`conversion: ${(performance.now() - t0).toFixed(1)} ms`);
  key('Enter');
  key('F10');
  assert.ok(note().endsWith('今日はいい天気です'), note());
} else {
  console.log('no dict.bin.gz: conversion not checked');
}
key('KanaMode');

// Turning a phone: another panel, with the unsaved text and the app in front.
type(' Unsaved');
const saved = note();
const t1 = performance.now();
assert.equal(call('web_resize', ['string'], ['640x200']), 1);
console.log(`another panel: ${(performance.now() - t1).toFixed(1)} ms`);
assert.equal(size, '640x200');
assert.equal(note(), saved);                      // not saved by it
assert.equal(call('web_resize', ['string'], ['nonsense']), 0);
type('!');
key('F10');
assert.equal(note(), `${saved} Unsaved!`);
key('F15');
before = picture;
assert.equal(call('web_resize', ['string'], ['320x240']), 1);
assert.equal(call('web_resize', ['string'], ['640x200']), 1);
assert.equal(picture, before);                    // Calc still
key('F13');
if (existsSync(`${site}/dict.bin.gz`)) {
  key('KanaMode'); type('kyou'); key(' ', 'Space'); key('Enter'); key('KanaMode'); key('F10');
  assert.ok(note().endsWith('今日'), note());       // the dictionary too
}
assert.equal(call('web_resize', ['string'], ['792x272']), 1);
key('F13');

// Quitting starts it again, and what a page has not got does no harm.
key('q', 'KeyQ', CTRL);
key('F14'); key('Enter'); type('host'); key('Enter');   // Terminal
key('F21'); type('a thought'); key('F10');               // Capture
key('F22'); key('F15');                                  // Voice memo, Calc
type('2'); key('Enter'); type('3'); key('+');
assert.equal(call('web_step'), 1);
console.log('ok');
