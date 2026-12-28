// The keys under the screen: a row for what a keyboard may lack or the
// system may keep, F1 to F10, and a keyboard to type on, shown at first where
// there is probably no real one. Where there is room for its 14 columns it
// is the ESPuur200's own (keyboard/zmk-e200/boards/shields/lxm5x5), and else
// one of ten columns, as on a phone.

const SHIFT = 1, CTRL = 2, ALT = 4;         // E200_MOD_*
const FN = 256;                             // the page's own: it picks another key
const HOLD_MS = 400, REPEAT_MS = 60;
const SHIFTED = Object.fromEntries([...'`1234567890-=[]\\;\',./'].map((c, i) => [c, '~!@#$%^&*()_+{}|:"<>?'[i]]));

// A key is [label, what it does, width]: in half keys, 2 if not given. What
// it does is a KeyboardEvent.key, or a name in `special` or `states` below.
const chars = (s) => [...s].map((c) => [c, c]);
const fkeys = (n) => Array.from({ length: n }, (_, i) => [`F${i + 1}`, `F${i + 1}`]);

const TOP = [
  ['Esc', 'Escape', 4], ['Menu', 'menu', 4], ['Apps', 'F20', 4], ['かな', 'KanaMode', 4],
  ['Keyboard', 'toggle', 4], ...fkeys(10),
];

// The ESPuur200's keys in their places. Neighbours that do the same there
// are one here (the left Shift, the three of Space), but the second F10 is a
// gap; Hide, Caps, Menu and Apps have the places of ON, Cmd+Space and the two
// Cmd keys.
const FULL = [
  ['Esc', 'Escape'], ...fkeys(10), ['', ''], ['Del', 'Delete'], ['Hide', 'toggle'],
  ...chars('`1234567890-='), ['⌫', 'Backspace'],
  ['Tab', 'Tab'], ...chars('qwertyuiop[]\\'),
  ['Caps', 'caps'], ['', '', 1], ...chars("asdfghjkl;'"), ['Enter', 'Enter', 3],
  ['⇧', 'shift', 4], ...chars('zxcvbnm,./'), ['↑', 'ArrowUp'], ['⇧', 'shift'],
  ['Ctrl', 'ctrl'], ['Alt', 'alt'], ['Menu', 'menu'], ['英数', ''], ['Space', ' ', 6], ['かな', 'KanaMode'],
  ['Apps', 'F20'], ['Fn', 'fn'], ['Ctrl', 'ctrl'], ['←', 'ArrowLeft'], ['↓', 'ArrowDown'], ['→', 'ArrowRight'],
];
const compact = (a, b, c) => [
  ...chars('1234567890'), ...chars(a), ...chars(b),
  ['⇧', 'shift', 3], ...chars(c), ['⌫', 'Backspace', 3],
  ['Ctrl', 'ctrl', 3], ['Alt', 'alt', 3], ['#+=', 'symbols', 3], ['Space', ' ', 4], ...chars(',.'), ['Enter', 'Enter', 3],
  ['Fn', 'fn', 4], ['Tab', 'Tab', 4],
  ['←', 'ArrowLeft', 3], ['↓', 'ArrowDown', 3], ['↑', 'ArrowUp', 3], ['→', 'ArrowRight', 3],
];
const LETTERS = compact('qwertyuiop', 'asdfghjkl-', 'zxcvbnm');
const SYMBOLS = compact('+-*/=()[]%', '!?:;\'"@#`_', '<>{}\\|~');
const PANELS = [['F1', 'F4'], ['F5', 'F8'], ['F9', 'F10']]; // the HP 200LX's groups of F keys
const NAMES = { '⇧': 'Shift', '⌫': 'Backspace', '←': 'Left', '↓': 'Down', '↑': 'Up', '→': 'Right', '#+=': 'Symbols' };

// With Fn, as on the ESPuur200 keyboards: what the key sends, its label and
// its modifiers. The rest are as without it.
const WITH_FN = {
  1: ['F13', 'Notes'], 2: ['F14', 'Term'], 3: ['F15', 'Calc'], 4: ['F16', 'Filer'], 5: ['F17', 'Chat'],
  6: ['F18', 'App6'], 7: ['F19', 'App7'], 8: ['F20', 'Apps'], 9: ['F21', 'Capt'], 0: ['F22', 'Memo'],
  '-': ['F23', 'Rec'], '=': ['F24', 'Stop'], Backspace: ['Delete', 'Del'], Delete: ['Insert', 'Ins'],
  ArrowLeft: ['Home', 'Home'], ArrowDown: ['PageDown', 'PgDn'], ArrowUp: ['PageUp', 'PgUp'], ArrowRight: ['End', 'End'],
  ' ': ['r', 'Space', CTRL | ALT],          // the e-paper's refresh: nothing to see here
};
const REPEATS = /^(Arrow|Backspace|Delete| )/;
const KEEPS = /^(Arrow|KanaMode|F20)/;      // these leave the modifiers on

// Puts the keys into `top` and `board`. `press(key, code, mods)` and `menu()`
// are the page's; `changed()` is called when the keyboard comes or goes.
// Returns full(on), which chooses the layout.
export function makeKeyboard(top, board, { press, menu, changed }) {
  let mods = 0, caps = false, symbols = false, full = false, held = 0;
  let altDown = null;                       // Alt under a finger: since when, and whether a key came

  const release = () => { clearTimeout(held); held = 0; };
  const shown = (key) => (/^[a-z]$/.test(key) ? (!!(mods & SHIFT) !== caps ? key.toUpperCase() : key)
    : mods & SHIFT ? SHIFTED[key] ?? key : key);
  const special = {
    menu,
    toggle() { show(board.hidden); changed(); },
    shift() { mods ^= SHIFT; },
    ctrl() { mods ^= CTRL; },
    alt() { if (mods) mods ^= ALT; else menu(); },
    fn() { mods ^= FN; },
    caps() { caps = !caps; },
    symbols() { symbols = !symbols; fill(); },
  };
  const states = { shift: () => mods & SHIFT, ctrl: () => mods & CTRL, alt: () => mods & ALT,
    fn: () => mods & FN, caps: () => caps, symbols: () => symbols };

  // What a key does now, to do again while it is held.
  function meaning(key) {
    if (special[key]) return special[key];
    if (key === 'KanaMode' || key === 'F20') return () => press(key);
    const m = mods & ~FN;
    if (mods & FN && WITH_FN[key]) {
      const [name, , more = 0] = WITH_FN[key];
      return () => press(name, '', m | more);
    }
    const name = [...key].length === 1 ? shown(key) : key;
    return () => press(name, /^\d$/.test(key) ? `Digit${key}` : '', m);
  }

  // Alt does what a real one does: alone it opens the menus, when let go, and
  // under a finger it goes with the keys pressed meanwhile. After Ctrl, Shift
  // or Fn, or held for a moment, it stays for the next key, as they do.
  function altPress() {
    if (mods & ALT) mods &= ~ALT;
    else {
      mods |= ALT;
      altDown = { at: performance.now(), used: false };
    }
    refresh();
  }

  function altRelease(up) {
    if (!altDown) return;
    const { at, used } = altDown;
    altDown = null;
    if (!up || used) mods &= ~ALT;
    else if (mods === ALT && performance.now() - at < HOLD_MS) {
      mods = 0;
      menu();
    }
    refresh();
  }

  function act(key) {
    if (altDown && !states[key]) altDown.used = true;
    const run = meaning(key);
    run();
    // For one key only, but Shift, Ctrl, Alt and Fn stay for a run of arrows.
    if (!special[key] && !KEEPS.test(key)) mods = altDown ? ALT : 0;
    refresh();
    return run;
  }

  function hold(run, wait) {
    held = setTimeout(() => { run(); hold(run, REPEAT_MS); }, wait);
  }

  function button([label, key, width = 2]) {
    const b = document.createElement(label ? 'button' : 'span');
    b.style.gridColumn = `span ${width}`;
    if (!label) return b;                   // a gap
    b.type = 'button';
    b.tabIndex = -1;                        // Tab, Space and Enter belong to the program
    b.textContent = b.dataset.label = label;
    b.dataset.key = key;
    b.classList.toggle('num', /^\d$/.test(key) || (full && /^[-=]$/.test(key)));
    b.disabled = !key;                      // 英数: the ESPuur200 has no use for it yet
    // At the touch, not at the release, so that quick typing keeps up.
    b.addEventListener('pointerdown', (e) => {
      e.preventDefault();                   // keep the focus off it
      if (e.button !== 0) return;
      release();
      if (key === 'alt') return altPress();
      const run = act(key);
      if (REPEATS.test(key)) hold(run, HOLD_MS);
    });
    for (const end of ['pointerup', 'pointercancel', 'pointerleave']) b.addEventListener(end, release);
    if (key === 'alt') {
      for (const end of ['pointerup', 'pointercancel', 'pointerleave']) b.addEventListener(end, () => altRelease(end === 'pointerup'));
    }
    b.addEventListener('contextmenu', (e) => e.preventDefault());
    // A screen reader's click comes with no pointer before it.
    b.addEventListener('click', (e) => { if (e.detail === 0) act(key); });
    return b;
  }

  // The buttons of a layout, the F keys on their panels.
  function buttons(keys) {
    const all = [];
    for (let i = 0; i < keys.length; i++) {
      const to = PANELS.find(([first]) => first === keys[i][0])?.[1];
      if (!to) { all.push(button(keys[i])); continue; }
      const group = keys.slice(i, keys.findIndex(([label]) => label === to) + 1);
      const panel = document.createElement('span');
      panel.className = 'panel';
      panel.style.setProperty('--span', group.reduce((sum, [, , width = 2]) => sum + width, 0));
      panel.append(...group.map(button));
      all.push(panel);
      i += group.length - 1;
    }
    return all;
  }

  function fill() {
    release();
    board.classList.toggle('full', full);
    board.replaceChildren(...buttons(full ? FULL : symbols ? SYMBOLS : LETTERS));
  }

  // The full keyboard has all that is in the top rows.
  function show(on) {
    board.hidden = !on;
    top.hidden = on && full;
  }

  function refresh() {
    for (const b of [...top.querySelectorAll('button'), ...board.querySelectorAll('button')]) {
      const { key, label } = b.dataset;
      if (states[key]) b.setAttribute('aria-pressed', String(!!states[key]()));
      if (key === 'toggle' && b.parentElement === top) b.setAttribute('aria-pressed', String(!board.hidden));
      const fn = mods & FN && WITH_FN[key];
      b.classList.toggle('fn', !!fn && fn[1].length > 1 && key !== ' ');
      b.classList.toggle('shifted', !fn && !!(mods & SHIFT) && key in SHIFTED);
      b.classList.toggle('word', [...label].length > 1);
      b.textContent = fn ? fn[1] : key.length === 1 && key !== ' ' ? shown(key) : label;
      b.setAttribute('aria-label', NAMES[b.textContent] ?? b.textContent);
    }
  }

  window.addEventListener('blur', release);
  top.replaceChildren(...buttons(TOP));
  show(matchMedia('(pointer: coarse)').matches);
  fill();
  refresh();

  return (on) => {
    if (on === full) return;
    full = on;
    symbols = false;
    mods = 0;
    altDown = null;
    fill();
    show(!board.hidden);
    refresh();
  };
}
