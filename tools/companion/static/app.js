// Situation Library companion app (build plan Phase 7). Talks to server.py; scripts are Eddienput files (eddie.js).
'use strict';

const $ = (sel, root = document) => root.querySelector(sel);
const el = (tag, props = {}, ...kids) => {
  const n = Object.assign(document.createElement(tag), props);
  for (const k of kids) n.append(k);
  return n;
};

const EMPTY = document.getElementById('empty').cloneNode(true);

const state = {
  lib: { situations: [], decks: [], library: '' },
  tab: 'situations',
  selected: null,      // situation path or deck file
  detail: null,
  variant: {},         // situation path -> the variant shown ("" = the original recording)
  scriptTab: {},       // situation path -> the character tab shown (p1 / p2), kept when the page redraws
};

// ---------------------------------------------------------------- server

async function api(path, { method = 'GET', body, raw } = {}) {
  const opts = { method, headers: {} };
  if (method === 'POST') opts.headers['X-Situation-Library'] = '1';
  if (raw) opts.body = raw;
  else if (body !== undefined) { opts.body = JSON.stringify(body); opts.headers['Content-Type'] = 'application/json'; }
  const res = await fetch(path, opts);
  const data = await res.json().catch(() => ({ error: `server returned ${res.status}` }));
  if (!res.ok || data.error) throw new Error(data.error || `server returned ${res.status}`);
  return data;
}

let toastTimer;
function toast(text, bad = false) {
  const t = $('#toast');
  t.textContent = text;
  t.classList.toggle('bad', bad);
  t.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.remove('show'), bad ? 6000 : 2500);
}

const seconds = (frames) => `${(frames / 60).toFixed(1)} s`;
const when = (iso) => (iso ? iso.replace('T', ' ').slice(0, 16) : '');

// ---------------------------------------------------------------- library list

async function loadLibrary(select) {
  try {
    state.lib = await api('/api/library');
  } catch (e) {
    toast(`Couldn't read the library: ${e.message}`, true);
    return;
  }
  $('#library-path').textContent = state.lib.exists
    ? `Library: ${state.lib.library}  (app ${state.lib.version})`
    : `Library folder not found: ${state.lib.library}. Start the game with the mod once, or run server.py --library <path>.`;
  if (select !== undefined) state.selected = select;
  // opening a situation shows its matchup in the sidebar
  const sel = state.lib.situations.find((x) => x.path === state.selected);
  if (sel && !(isPair(sel, state.you, state.opp))) {
    if (!pairOf(sel).includes(state.you)) pick('you', sel.p1);
    pick('opp', sel.p1 === state.you ? sel.p2 : sel.p1);
  }
  renderSide();
  if (state.selected) open(state.selected);
}

// The sidebar: pick who you play, then the opponent (every character, the mirror first), then the situations for that
// pair, whichever side each character was on in the recording. Searching lists matches from the whole library.
function pick(key, value) {
  state[key] = value;
  try { localStorage.setItem(key === 'you' ? 'sideYou' : 'sideOpp', value || ''); } catch (e) { /* no storage */ }
}
try { state.you = localStorage.getItem('sideYou') || ''; state.opp = localStorage.getItem('sideOpp') || ''; } catch (e) { /* no storage */ }

const pairOf = (s) => [s.p1, s.p2];
function isPair(s, you, opp) {
  return you === opp ? s.p1 === you && s.p2 === you : pairOf(s).includes(you) && pairOf(s).includes(opp);
}
function matchesSearch(s, q) {
  return [s.name, s.notes, (s.tags || []).join(' '), s.p1, s.p2, ...(s.variants || []).map((v) => v.name)].join(' ').toLowerCase().includes(q);
}

function situationRow(s) {
  const meta = el('span', { className: 'row-meta' });
  if (s.old && [2, 3].includes(s.schema)) meta.append(el('span', { className: 'badge', textContent: 'Old format' }));
  else if (s.error) meta.append(el('span', { className: 'badge bad', textContent: "Won't load" }));
  if (s.mixups) meta.append(el('span', { textContent: 'Mixup' }));
  if ((s.variants || []).length) meta.append(el('span', { textContent: `${s.variants.length} variant${s.variants.length === 1 ? '' : 's'}` }));
  if (s.graded && (s.graded.p1 || s.graded.p2)) meta.append(el('span', { textContent: 'Graded' }));
  for (const t of s.tags || []) meta.append(el('span', { textContent: `#${t}` }));
  const b = el('button', { className: 'row', onclick: () => open(s.path) }, el('span', { className: 'row-name', textContent: s.name }), meta);
  if (state.selected === s.path) b.setAttribute('aria-current', 'true');
  return b;
}

function renderSide() {
  const list = $('#side-list');
  list.replaceChildren();
  $('#tab-situations').setAttribute('aria-selected', state.tab === 'situations');
  $('#tab-decks').setAttribute('aria-selected', state.tab === 'decks');

  if (state.tab === 'decks') {
    list.append(el('div', { className: 'side-actions' }, el('button', { className: 'button', textContent: 'New deck', onclick: newDeck })));
    if (!state.lib.decks.length) list.append(el('p', { className: 'side-empty', textContent: 'No decks yet. A deck is a set of situations.' }));
    for (const d of state.lib.decks) {
      const b = el('button', { className: 'row', onclick: () => open(d.file) },
        el('span', { className: 'row-name', textContent: d.name }),
        el('span', { className: 'row-meta', textContent: `${d.situations.length} situation${d.situations.length === 1 ? '' : 's'}` }));
      if (state.selected === d.file) b.setAttribute('aria-current', 'true');
      list.append(b);
    }
    return;
  }

  const all = state.lib.situations;
  const q = $('#search').value.trim().toLowerCase();
  if (q) {
    const hits = all.filter((s) => matchesSearch(s, q)).sort((x, y) => y.folder.localeCompare(x.folder));
    if (!hits.length) list.append(el('p', { className: 'side-empty', textContent: 'Nothing matches the search.' }));
    for (const s of hits) list.append(situationRow(s));
    return;
  }

  // who you play: every character, the ones with situations first
  const chars = (state.lib.characters || []).map((c) => c.name);
  const count = (name) => all.filter((s) => pairOf(s).includes(name)).length;
  if (!state.you || !chars.includes(state.you)) {
    const best = [...chars].sort((a, b) => count(b) - count(a))[0];
    pick('you', best || '');
  }
  const youSel = el('select', { className: 'you-select', ariaLabel: 'You play' });
  for (const n of [...chars].sort((a, b) => (count(b) > 0) - (count(a) > 0) || a.localeCompare(b))) {
    youSel.append(el('option', { value: n, textContent: count(n) ? `${n} (${count(n)})` : n }));
  }
  youSel.value = state.you;
  youSel.onchange = () => { pick('you', youSel.value); pick('opp', ''); renderSide(); };
  list.append(el('label', { className: 'you-row' }, el('span', { textContent: 'You play' }), youSel),
    el('div', { className: 'side-actions' }, el('button', { className: 'button small', textContent: 'New situation', onclick: () => newSituation(state.you, state.opp) })));

  if (state.opp) {
    const back = el('button', { className: 'back-row', textContent: `‹ ${state.you} vs ${state.opp === state.you ? 'Mirror' : state.opp}`, onclick: () => { pick('opp', ''); renderSide(); } });
    list.append(back);
    const shown = all.filter((s) => isPair(s, state.you, state.opp)).sort((x, y) => y.folder.localeCompare(x.folder));
    if (!shown.length) list.append(el('p', { className: 'side-empty', textContent: 'No situations for this matchup yet. Tag some in game with T, or make one with New situation.' }));
    for (const s of shown) list.append(situationRow(s));
    return;
  }

  // the opponents: the mirror first, then everyone else; ones with situations show how many
  if (!all.length) list.append(el('p', { className: 'side-empty', textContent: 'No situations yet. In a replay or training mode, press T where a situation starts and T again to save it.' }));
  const opps = [state.you, ...chars.filter((n) => n !== state.you)];
  for (const o of opps) {
    const n = all.filter((s) => isPair(s, state.you, o)).length;
    const b = el('button', { className: `row opp${n ? '' : ' none'}`, onclick: () => { pick('opp', o); renderSide(); } },
      el('span', { className: 'row-name', textContent: o === state.you ? `Mirror (${o})` : o }),
      el('span', { className: 'row-meta', textContent: n ? `${n} situation${n === 1 ? '' : 's'}` : '' }));
    list.append(b);
  }
}

// Saving: every editor saves by itself a moment after the last change (one request at a time; the latest change
// always ends up saved), with its state shown next to it. Ctrl+S saves at once. Opening something else first saves
// what's pending.
state.savers = [];
function autosaver(save, show, delay = 700) {
  let timer = null, running = false, again = false;
  async function run() {
    timer = null;
    if (running) { again = true; return; }
    running = true;
    show('Saving...');
    try {
      const msg = await save();
      show(msg || 'Saved', /^Not saved/.test(msg || ''));
    } catch (e) {
      show(`Not saved: ${e.message}`, true);
    }
    running = false;
    if (again) { again = false; run(); }
  }
  const saver = {
    schedule() { clearTimeout(timer); timer = setTimeout(run, delay); show('Unsaved changes'); },
    flush() { if (timer) { clearTimeout(timer); run(); } },
    pending: () => !!timer || running,
  };
  state.savers.push(saver);
  return saver;
}
function flushSavers() {
  for (const s of state.savers) s.flush();
  state.savers = [];
}
// the sidebar's lists again, without reopening what's shown (so typing isn't interrupted)
async function refreshLibrary() {
  try { state.lib = await api('/api/library'); renderSide(); } catch (e) { /* shown next time */ }
}
// a small status line: "Saved", or a problem in the error colour
function statusLine(elm) {
  return (msg, bad = false) => { elm.textContent = msg; elm.classList.toggle('bad', !!bad); };
}

function open(key) {
  flushSavers();
  state.selected = key;
  renderSide();
  if (key && key.endsWith('.json') && !key.includes('/')) openDeck(key);
  else if (key) openSituation(key);
}

// ---------------------------------------------------------------- situation detail

const SIDE_KEYS = ['p1', 'p2'];

async function openSituation(path) {
  flushSavers();
  let d;
  try {
    d = await api(`/api/situation?path=${encodeURIComponent(path)}`);
  } catch (e) {
    toast(e.message, true);
    return;
  }
  if (state.selected !== path) return;
  state.detail = d;
  const node = $('#tpl-situation').content.firstElementChild.cloneNode(true);
  $('#main').replaceChildren(node);
  const s = d.summary, j = d.json;

  // title and facts
  const name = $('.name', node);
  name.value = s.name;
  $('[data-export]', node).href = `/api/export?path=${encodeURIComponent(path)}`;
  $('[data-export]', node).download = `${s.folder}.zip`;
  $('[data-delete]', node).onclick = async () => {
    if (!confirm(`Delete "${s.name}" for good? Its scripts, variants and grading go with it.`)) return;
    try {
      await api('/api/situation/delete', { method: 'POST', body: { path } });
      toast('Deleted');
      state.selected = null;
      $('#main').replaceChildren(EMPTY.cloneNode(true));
      loadLibrary();
    } catch (e) { toast(e.message, true); }
  };
  // play it in the game: the mod picks the request up in training mode
  $('[data-play]', node).onclick = () => playInGame(path, state.variant[path] || '');
  const facts = $('[data-facts]', node);
  const src = s.source || {};
  facts.append(
    el('span', { textContent: `P1 ${s.p1}, P2 ${s.p2}` }),
    el('span', { textContent: `Saved ${when(s.created)}${src.kind ? ` from ${src.kind === 'replay' ? 'a replay' : 'training'}, round ${src.round}` : ''}` }),
  );
  const warn = $('[data-warn]', node);
  const warnings = [];
  if (s.error) warnings.push(s.error);
  if (warnings.length) { warn.hidden = false; warn.textContent = warnings.join(' '); }

  // details form
  const notes = $('[data-notes]', node), tags = $('[data-tags]', node);
  notes.value = s.notes || '';
  tags.value = (s.tags || []).join(', ');
  const deckBox = $('[data-deck-checks]', node);
  const inDeck = {};
  if (!state.lib.decks.length) deckBox.append(el('span', { textContent: 'No decks yet (Decks tab).' }));
  for (const deck of state.lib.decks) {
    const cb = el('input', { type: 'checkbox', checked: deck.situations.includes(path) });
    inDeck[deck.file] = cb;
    deckBox.append(el('label', {}, cb, deck.name));
  }
  // name, notes, tags and decks save by themselves
  const metaSaver = autosaver(async () => {
    if (!name.value.trim()) return 'Not saved: the name can\'t be empty';
    await api('/api/situation/meta', {
      method: 'POST',
      body: { path, name: name.value, notes: notes.value, tags: tags.value.split(',').map((t) => t.trim()).filter(Boolean) },
    });
    for (const deck of state.lib.decks) {
      const want = inDeck[deck.file].checked, has = deck.situations.includes(path);
      if (want === has) continue;
      const situations = want ? [...deck.situations, path] : deck.situations.filter((p) => p !== path);
      await api('/api/deck', { method: 'POST', body: { file: deck.file, name: deck.name, situations } });
    }
    await refreshLibrary();
    return 'Saved';
  }, statusLine($('[data-meta-state]', node)));
  for (const input of [name, notes, tags, ...Object.values(inDeck)]) input.addEventListener('input', () => metaSaver.schedule());
  // leaving a box saves it at once; Enter in the name (or tags) leaves the box
  for (const input of [name, notes, tags]) input.addEventListener('blur', () => metaSaver.flush());
  for (const input of [name, tags]) input.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') { ev.preventDefault(); input.blur(); } });

  // old-format situations: nothing to edit until the mod converts them
  if (s.old) {
    $('.scripts', node).hidden = true;
    $('[data-grading]', node).hidden = true;
  } else {
    let vid = state.variant[path] || '';
    if (vid && !(s.variants || []).some((v) => v.id === vid)) vid = '';
    state.variant[path] = vid;
    const dv = withVariant(d, vid);
    setupVariants(node, d, path, vid);
    const timeline = setupScripts(node, dv, path);
    setupGrading(node, dv, path, timeline); // grading.js
  }
}

// the move the inputs in frames a..b start: the first button pressed there, with the directions just before it, matched
// against the character's moves ("236S", "6D or 4D", "2K", c.S / f.S). [] when nothing matches.
function guessMove(frames, a, b, moves, from = 0) {
  let at = -1, pressed = 0;
  for (let i = a; i <= b && i < frames.length && at < 0; ++i) {
    const now = frames[i] & 0x1f0, before = i > 0 ? frames[i - 1] & 0x1f0 : 0;
    if (now & ~before) { at = i; pressed = now & ~before; }
  }
  if (at < 0) return [];
  const button = [['P', 0x10], ['K', 0x20], ['S', 0x40], ['H', 0x80], ['D', 0x100]].find(([, bit]) => pressed & bit)[0];
  const dirs = [];
  for (let i = Math.max(from, at - 25); i <= at; ++i) { const p = eddie.padOf(frames[i]); if (dirs[dirs.length - 1] !== p) dirs.push(p); }
  const pad = eddie.padOf(frames[at]);
  const have = new Set(moves.map((m) => m.input));
  // specials: the motion's directions in order before the press
  let best = null;
  for (const m of moves) {
    const x = /^([1-9]{2,})[\[\]]?([PKSHD])[\[\]]?$/.exec(m.input);
    if (!x || x[2] !== button) continue;
    let k = 0;
    for (const p of dirs) if (k < x[1].length && p === Number(x[1][k])) ++k;
    if (k === x[1].length && (!best || x[1].length > best[1])) best = [m.input, x[1].length];
  }
  if (best) return [best[0]];
  if (button === 'D' && (pad === 6 || pad === 4) && have.has('6D or 4D')) return ['6D or 4D'];
  const digit = [1, 3].includes(pad) ? 2 : [4, 6].includes(pad) && have.has(`${pad}${button}`) ? pad : pad === 2 ? 2 : 5;
  if (digit === 5 && button === 'S') return ['c.S', 'f.S'].filter((x) => have.has(x));
  const normal = `${digit}${button}`;
  return have.has(normal) ? [normal] : have.has(`5${button}`) ? [`5${button}`] : [];
}

// ---------------------------------------------------------------- variants

// the situation as one variant sees it: its scripts, CPU settings, conditions and timing ("" = the recording)
function withVariant(d, vid) {
  if (!vid) return { ...d, variant: '' };
  const v = (d.json.variants || []).find((x) => x.id === vid) || {};
  const sc = v.scripts || {};
  const summary = {
    ...d.summary,
    lead_in: v.frames_before_tag ?? d.summary.lead_in,
    length: v.length_frames ?? d.summary.length,
    takeover: v.takeover ?? d.summary.takeover,
    scripts: Object.fromEntries(SIDE_KEYS.map((k) => [k, { ...(d.summary.scripts[k] || {}), file: (sc[k] || {}).file, then: (sc[k] || {}).then || 'idle' }])),
  };
  return { ...d, json: { ...d.json, scripts: sc, practise: v.practise || {} }, summary, scripts: d.variant_scripts[vid] || {}, variant: vid };
}

// recorded inputs per character, or null
function recordedFrames(d) {
  const r = d.json.as_recorded;
  return r ? { p1: eddie.parseRle(r.p1 || []), p2: eddie.parseRle(r.p2 || []) } : null;
}

function setupVariants(node, d, path, vid) {
  const bar = $('[data-variants]', node), note = $('[data-variant-note]', node);
  const s = d.summary;
  const show = (id) => { state.variant[path] = id; openSituation(path); };
  const tab = (id, label) => {
    const b = el('button', { className: 'tab', textContent: label, onclick: () => show(id) });
    b.setAttribute('role', 'tab');
    b.setAttribute('aria-selected', id === vid);
    return b;
  };
  bar.replaceChildren(tab('', 'Original'), ...(s.variants || []).map((v) => tab(v.id, v.name)));
  const make = async (from) => {
    const name = prompt('Name the variant', from ? `${(s.variants.find((v) => v.id === from) || {}).name} copy` : 'Edit');
    if (name == null) return;
    try {
      const res = await api('/api/situation/variant', { method: 'POST', body: { path, action: 'new', from, name } });
      state.variant[path] = res.variant;
      await loadLibrary(path);
    } catch (e) { toast(e.message, true); }
  };
  bar.append(el('button', { className: 'button small', textContent: vid ? 'Duplicate' : 'Add new variant', onclick: () => make(vid) }));
  if (vid) {
    const v = s.variants.find((x) => x.id === vid);
    bar.append(
      el('button', { className: 'button small quiet', textContent: 'Rename', onclick: async () => {
        const name = prompt('Rename the variant', v.name);
        if (!name) return;
        try { await api('/api/situation/variant', { method: 'POST', body: { path, action: 'rename', id: vid, name } }); await loadLibrary(path); } catch (e) { toast(e.message, true); }
      } }),
      el('button', { className: 'button small quiet', textContent: 'Delete', onclick: async () => {
        if (!confirm(`Delete the variant "${v.name}" and its scripts?`)) return;
        try { await api('/api/situation/variant', { method: 'POST', body: { path, action: 'delete', id: vid } }); state.variant[path] = ''; await loadLibrary(path); } catch (e) { toast(e.message, true); }
      } }));
  }
  const scratch = !d.json.as_recorded;
  if (scratch) bar.firstChild.textContent = 'Main';
  note.textContent = vid
    ? 'A variant: its own scripts, timing, CPU settings and grading. In game it\'s listed under the situation.'
    : scratch
      ? 'Made from scratch: write both scripts here. Variants are copies to try other versions.'
      : 'The original: it starts as it was played, and you can edit it (mixups too). Reset to original always puts the recording back. Variants are copies to try other versions.';
}

// after a save: say it's saved, then, if the game has this situation (and variant) loaded, wait for the mod to load
// the change (it checks twice a second and says so in its heartbeat) and say that
async function confirmLoaded(path, variant, what, show = null) {
  const saved = Math.floor(Date.now() / 1000) - 1;
  const say = (msg, bad = false) => (show ? show(msg, bad) : toast(msg, bad));
  if (!show) say(`${what}.`);
  try {
    let game = await api('/api/game');
    const here = (g) => g.loaded && g.loaded.path === path && (g.loaded.variant || '') === (variant || '');
    if (game.age == null || game.age > 6 || !here(game)) return;
    for (let i = 0; i < 10; ++i) {
      await new Promise((r) => setTimeout(r, 400));
      game = await api('/api/game');
      if (here(game) && game.loaded.loaded_at >= saved) { say(`${what}, loaded in the game`); return; }
    }
    say(`${what}. The game hasn't picked it up yet (it reloads twice a second in training mode).`, true);
  } catch (e) { /* the save itself worked */ }
}

async function playInGame(path, variant) {
  const noAnswer = 'No answer from game: open training mode with the same two characters. (After an update, the mod has to be rebuilt and installed first.)';
  try {
    // the mod writes a heartbeat every 2 s in training mode: without a recent one, nothing would pick the request up
    const game = await api('/api/game');
    if (game.age == null || game.age > 6) { toast(noAnswer, true); return; }
    const { time } = await api('/api/play', { method: 'POST', body: { path, variant } });
    for (let i = 0; i < 8; ++i) {
      await new Promise((r) => setTimeout(r, 400));
      const res = await api(`/api/play_result?time=${time}`);
      if (res.done) { toast(`Game: ${res.message}`); return; }
    }
    toast(noAnswer, true);
  } catch (e) { toast(e.message, true); }
}

// ---------------------------------------------------------------- scripts: text + timeline

const ROWS = [
  { key: 'dir', label: 'Direction' },
  { key: 'P', bit: 0x10, color: '--p' }, { key: 'K', bit: 0x20, color: '--k' }, { key: 'S', bit: 0x40, color: '--s' },
  { key: 'H', bit: 0x80, color: '--h' }, { key: 'D', bit: 0x100, color: '--d' },
  { key: 'Dash', bit: 0x400, color: '--dir' }, { key: 'RC', bit: 0x800, color: '--dir' },
];
const CELL = 15, LABEL = 84, RULER = 20, STATE_ROW = 20, DIR_ROW = 22, BTN_ROW = 15, LANE = 14;

function setupScripts(node, d, path) {
  const s = d.summary;
  const rec = recordedFrames(d);
  const thenSel = $('[data-then]', node), thenLabel = $('[data-then-label]', node);
  const tabs = $('[data-script-tabs]', node);
  const text = $('[data-text]', node), parseOut = $('[data-parse]', node);
  const showSaved = statusLine($('[data-save-state]', node));
  const canvas = $('[data-timeline]', node), hint = $('[data-hint]', node);
  const tools = $('[data-tools]', node);

  let showRec = false;
  try { showRec = localStorage.getItem('showRecording') === '1'; } catch (e) { /* no storage */ }
  // tracks: the script as mixup options, each from the first frame (eddie.tracksOf); track 0 is the first option
  const ed = { key: null, saved: '', frames: [], tracks: [], track: 0, split: 0, editable: false, sel: null, anchor: null, undo: [],
    lead: s.lead_in, end: s.lead_in + s.length, takeover: s.takeover !== false, pos: { ...(s.positions || { p1: 0, p2: 0 }) }, meter: { ...(s.meter || { p1: 0, p2: 0 }) } };
  const trackBar = $('[data-tracks]', node);
  const insertRow = $('[data-insert-move]', node);
  const md = d.movedata || {};
  const copyTracks = (tracks) => tracks.map((t) => ({ weight: t.weight, frames: t.frames.slice() }));

  const optionName = (t) => ((((d.json.scripts || {})[ed.key] || {}).mixup_names || [])[0] || [])[t] || '';

  // what to compare with and label for each character's script: its recorded inputs and states (input frame i plays
  // on rep frame i + 1), the takeover and the end
  function info(key) {
    return { rec: rec && rec[key], state: (i) => d.context[i + 1] && d.context[i + 1][key], takeover: ed.lead, span: ed.end };
  }
  // a recorded state as people read it: the move's name, else the state without "CmnAct"
  function stateLabel(key, st) {
    const t = (d.actions[key] || {})[st];
    return t && t.label && t.notation ? t.label : st.replace(/^CmnAct/, '');
  }

  function select(key) {
    scriptSaver.flush(); // the other character's script, if it has changes waiting
    ed.key = key;
    state.scriptTab[path] = key;
    for (const b of tabs.children) b.setAttribute('aria-selected', b.dataset.key === key);
    thenLabel.textContent = `${s[key]} as the CPU, after this script`;
    thenSel.value = s.scripts[key].then || 'idle';
    ed.saved = d.scripts[key] || '';
    text.value = ed.saved;
    text.readOnly = !(key in d.scripts);
    ed.undo = [];
    ed.sel = null;
    ed.track = 0;
    ed.lastMove = null;
    fromText();
    dirty();
  }

  function fromText() {
    try {
      const script = eddie.parse(text.value);
      const tracks = eddie.tracksOf(script);
      const loops = /^\s*loop\b/m.test(text.value);
      if (tracks && !loops) {
        ed.tracks = tracks;
        ed.split = tracks.split || 0;
        ed.track = Math.min(ed.track, tracks.length - 1);
        ed.frames = tracks[ed.track].frames;
      } else {
        const frames = eddie.playFirst(script);
        frames.pop(); // the release frame Eddienput adds at the end; the writer puts it back
        ed.tracks = [{ weight: 1, frames }];
        ed.track = 0;
        ed.frames = frames;
      }
      ed.editable = !!tracks && !loops;
      const mixups = script.parts.filter((p) => p.length > 1).length;
      parseOut.className = 'parse';
      parseOut.textContent = `${ed.frames.length} frames` + (mixups > 1 || loops ? `, ${mixups} mixups${loops ? ' and a loop' : ''} (the timeline shows the first option of each)` : '');
    } catch (e) {
      parseOut.className = 'parse bad';
      parseOut.textContent = e.message;
      ed.editable = false;
    }
    hint.textContent = !(ed.key in d.scripts)
      ? 'No script file for this situation.'
      : ed.editable
        ? 'Drag to select frames, then type 1-9 for a direction (again to clear it, 5 = neutral), P K S H D for a button, Shift+D for Dash, R for RC, Delete to clear, arrows to move (Ctrl: 10 frames, Shift: the end), : to move the selection by a number. Changes save by themselves.'
        : 'This script has a loop or more than one mixup, or doesn\'t parse: edit it as text.';
    for (const b of tools.querySelectorAll('button')) b.disabled = !ed.editable;
    $('[data-reset-rec]', node).disabled = !rec;
    renderTracks();
    renderInsert();
    draw();
  }

  // Everything here saves by itself and the game loads it: the script, the takeover and end, start positions and tension.
  // A script is saved as it was when changed (the character tab can change before the save runs); one that doesn't
  // parse waits until it does.
  const timingDirty = () => ed.lead !== s.lead_in || ed.end !== s.lead_in + s.length || ed.takeover !== (s.takeover !== false);
  const posDirty = () => SIDE_KEYS.some((k) => ed.pos[k] !== (s.positions || {})[k]);
  const meterDirty = () => SIDE_KEYS.some((k) => ed.meter[k] !== (s.meter || {})[k]);
  const pendingScripts = {};
  const scriptSaver = autosaver(async () => {
    const said = [];
    for (const [key, value] of Object.entries(pendingScripts)) {
      try { eddie.parse(value); } catch (e) { return `Not saved: ${s[key]}'s script doesn't parse (${e.message})`; }
      await api('/api/situation/script', { method: 'POST', body: { path, key, text: value, variant: d.variant } });
      d.scripts[key] = value;
      if (ed.key === key) ed.saved = value;
      delete pendingScripts[key];
      if (d.onScriptSaved) d.onScriptSaved(); // grading follows the saved script's mixups
      said.push('script');
    }
    const timed = timingDirty(), placed = posDirty(), metered = meterDirty();
    if (timed || placed || metered) {
      const body = { path, variant: d.variant };
      if (timed) body.timing = { lead_in: ed.lead, length: ed.end - ed.lead, takeover: ed.takeover };
      if (placed) body.positions = { ...ed.pos };
      if (metered) body.meter = { ...ed.meter };
      await api('/api/situation/meta', { method: 'POST', body });
      if (timed) { s.lead_in = ed.lead; s.length = ed.end - ed.lead; s.takeover = ed.takeover; }
      if (placed) s.positions = { ...ed.pos };
      if (metered) s.meter = { ...ed.meter };
      await refreshLibrary();
    }
    confirmLoaded(path, d.variant, 'Saved', showSaved);
    return 'Saved';
  }, showSaved);
  function dirty() {
    if (ed.key && text.value !== ed.saved) pendingScripts[ed.key] = text.value;
    else if (ed.key) delete pendingScripts[ed.key];
    if (Object.keys(pendingScripts).length || timingDirty() || posDirty() || meterDirty()) scriptSaver.schedule();
  }

  function edit(change) {
    if (!ed.editable) return;
    ed.undo.push({ tracks: copyTracks(ed.tracks), track: ed.track, split: ed.split });
    if (ed.undo.length > 200) ed.undo.shift();
    change(ed.frames);
    // the frames before the options start are shared: an edit there goes into every option
    if (ed.tracks.length > 1) {
      for (const t of ed.tracks) {
        if (t.frames === ed.frames) continue;
        for (let i = 0; i < ed.split; ++i) t.frames[i] = i < ed.frames.length ? ed.frames[i] : 0;
      }
    }
    writeTracks();
  }
  // the tracks back into the script text (one track: plain inputs; more: a mixup, startmix / option / endmix)
  function writeTracks() {
    // a variant's script has no notes about what was recorded (they don't hold for an edit)
    text.value = eddie.compose(ed.tracks, d.variant ? [] : eddie.headerComments(text.value), ed.split).text;
    fromText();
    dirty();
  }

  // ---- the combo console: type numpad notation ("6P > 2K xx 236S", combo.js), Enter writes it from the selected frame,
  // timed from the measured move data. Tab completes a move; Up brings back the last line.
  ed.history = ed.history || [];
  const measured = (input, ctx) => { const m = md[ed.key] && md[ed.key].moves[input]; return m ? m[ctx] : null; };
  const kindOf = (input) => ((d.moves[ed.key] || []).find((x) => x.input === input) || {}).type || '';
  // the cancel window B has out of A, by name or by class (special / super cancels)
  function cancelWindow(a, b, ctx) {
    const m = measured(a, ctx);
    if (!m || !(m.valid || m.hand)) return null;
    const c = m.cancels || {};
    if (c[b]) return c[b];
    if ((b === 'c.S' || b === 'f.S') && c['5S']) return c['5S']; // one follow-up for both (same input)
    const kind = kindOf(b);
    if ((kind === 'special' || kind === 'other') && c.special) return c.special;
    if (kind === 'super' && c.super) return c.super;
    return null;
  }
  // what the console knows about this character's moves (shown under an empty line)
  function moveDataNote(data) {
    if (!data) return `${s[ed.key]} has no move file or measured moves yet: only dlN timing works.`;
    if (data.move_file_error) return `Move file can't be read: ${data.move_file_error}`;
    const parts = [];
    if (!data.move_file) parts.push(`No move file for ${s[ed.key]} yet: cancels are the measurer's, not tested by hand.`);
    else if (Object.values(data.moves).some((m) => ['hit', 'block', 'whiff'].some((c) => Object.values((m[c] || {}).cancels || {}).some((w) => w.draft)))) parts.push('Some cancels are drafts (not tested yet): they show "(draft)".');
    if (!Object.values(data.moves).some((m) => ['hit', 'block', 'whiff'].some((c) => (m[c] || {}).valid))) parts.push('No frame data yet: links need dlN.');
    return parts.join(' ');
  }
  // checking the timeline against the move data: each move found in the frames, and a warning for any pressed while
  // the move before is still busy without being one of its cancels (a window on hit, block or whiff: any will do)
  const BUTTON_OF = { 0x10: 'P', 0x20: 'K', 0x40: 'S', 0x80: 'H', 0x100: 'D' };
  function identify(f, i, prev) {
    const moves = d.moves[ed.key] || [];
    const known = (x) => moves.some((m) => m.input === x) || !!(md[ed.key] && md[ed.key].moves[x]);
    // a button pressed during a move that has it as a follow-up (214S then S: 214S~S, a rekka) is that follow-up
    const pressed = (f[i] & 0x1f0) & ~(i > 0 ? f[i - 1] & 0x1f0 : 0);
    const b = Object.entries(BUTTON_OF).find(([bit]) => pressed & Number(bit));
    if (prev && b && known(`${prev.input}~${b[1]}`)) return [`${prev.input}~${b[1]}`];
    // otherwise a move of its own, its motion read only from the directions after the move before
    return guessMove(f, i, i, moves, prev ? prev.press + 1 : 0);
  }
  const checkOpts = () => ({ measured, kindOf, identify });
  function recheck() {
    ed.problems = ed.editable && md[ed.key] ? combo.check(ed.frames, checkOpts()).problems : [];
    if (!ed.problemsEl) return;
    ed.problemsEl.hidden = !ed.problems.length;
    ed.problemsEl.textContent = ed.problems.length ? 'Warning: ' + ed.problems.map((p) => p.message).join('.  ') : '';
  }
  // the problems writing these steps would make (at their own presses): a message, or ""
  function clashes(steps) {
    const presses = new Set(steps.map((st) => st.press));
    const after = combo.check(combo.write(ed.frames.slice(), steps), checkOpts()).problems.filter((p) => presses.has(p.press));
    return after.map((p) => `${p.message}${p.earliest > 0 ? `. The earliest it can come out: frame ${p.earliest}` : ''}`).join('.  ');
  }
  // a move's frame data in a few words, for the insert list ("13f, -5 on block")
  function frameDataText(key) {
    const m = md[ed.key] && md[ed.key].moves[key];
    if (!m) return '';
    const fv = (c) => (m[c] && m[c].valid && m[c].frame_viewer) || null;
    const base = fv('whiff') || fv('hit') || fv('block');
    if (!base) return '';
    const blk = fv('block');
    const adv = blk && blk.advantage != null ? `, ${blk.advantage > 0 ? '+' : ''}${blk.advantage} on block` : '';
    return `${base.startup}f${adv}`;
  }
  function planLine(text) {
    if (!ed.sel && !text.trim()) return null;
    return combo.plan(text, {
      start: ed.sel ? ed.sel[0] : 0, ctx: 'hit', moves: (d.moves[ed.key] || []).map((m) => m.input),
      measured: (k, c) => measured(k, c), kindOf,
      inputOf: (k) => { const m = md[ed.key] && md[ed.key].moves[k]; return m && m.input_frames && m.input_frames.length ? m.input_frames : null; },
    });
  }
  function renderInsert() {
    insertRow.replaceChildren();
    ed.preview = null;
    if (!ed.editable) return;
    const data = md[ed.key];
    // insert one move on the selected frame, picked from a searchable list (checked like the console)
    const pickId = `insert-moves-${Math.random().toString(36).slice(2)}`;
    const pickList = el('datalist', { id: pickId });
    const byLabel = new Map();
    for (const m of d.moves[ed.key] || []) {
      if (!data || !data.moves[m.input]) continue;
      const fd = frameDataText(m.input);
      const label = fd ? `${m.label}  (${fd})` : m.label;
      byLabel.set(label, m.input);
      pickList.append(el('option', { value: label }));
    }
    const picker = el('input', { type: 'search', className: 'insert-move', disabled: !byLabel.size,
      placeholder: byLabel.size ? 'Insert move...' : `No move data for ${s[ed.key]} yet` });
    picker.setAttribute('list', pickId);
    picker.setAttribute('aria-label', 'Insert a move on the selected frame');
    const insertPicked = () => {
      const key = byLabel.get(picker.value);
      if (!key) return;
      picker.value = '';
      if (!ed.sel) { toast('Select the frame to put it on first.', true); return; }
      const r = planLine(key === '6D or 4D' ? '6D' : key);
      if (!r || r.error) { toast(r ? r.error : 'Nothing to write', true); return; }
      const clash = clashes(r.steps); // a warning: it's written, and stays marked on the timeline
      ed.lastMove = { input: r.steps[0].key, press: r.steps[0].press };
      edit((frames) => combo.write(frames, r.steps));
      toast(`Inserted ${key}, pressed on frame ${r.steps[0].press}${clash ? ` (warning: ${clash})` : ''}`);
    };
    picker.addEventListener('change', insertPicked);
    picker.addEventListener('input', () => { if (byLabel.has(picker.value)) insertPicked(); });
    const line = el('input', { className: 'combo-line', placeholder: 'Combo: 6P > 2K xx 236S   (select the frame to start on, Enter writes it, Tab completes)', spellcheck: false });
    line.setAttribute('aria-label', 'Combo in numpad notation');
    const info = el('div', { className: 'combo-info' });
    let tabState = null; // cycling through completions
    const refresh = () => {
      const text = line.value;
      if (!text.trim()) { ed.preview = null; info.textContent = moveDataNote(data); draw(); return; }
      if (!ed.sel) { info.textContent = 'Select the frame to start on.'; ed.preview = null; draw(); return; }
      const r = planLine(text);
      ed.preview = r && !r.error ? r.steps : null;
      const clash = r && !r.error ? clashes(r.steps) : '';
      info.className = r && r.error ? 'combo-info bad' : clash ? 'combo-info warn' : 'combo-info';
      info.textContent = r.error ? r.error : clash ? `Warning: ${clash}` : r.steps.map((st) => `${st.input}${st.ctx !== 'hit' ? `(${st.ctx})` : ''} on frame ${st.press}${st.how !== 'start' ? ` (${st.how})` : ''}`).join(',  ');
      draw();
    };
    line.addEventListener('input', () => { tabState = null; refresh(); });
    line.addEventListener('keydown', (ev) => {
      if (ev.key === 'Tab') {
        ev.preventDefault();
        if (!tabState) {
          const options = combo.complete(line.value, (d.moves[ed.key] || []).map((m) => m.input));
          if (!options.length) return;
          tabState = { base: line.value.replace(/\S*$/, ''), options, i: 0 };
        } else {
          tabState.i = (tabState.i + 1) % tabState.options.length;
        }
        line.value = tabState.base + tabState.options[tabState.i];
        refresh();
        if (tabState.options.length > 1) info.textContent = `Tab: ${tabState.options.join('  ')}   ` + info.textContent;
        return;
      }
      if (ev.key === 'ArrowUp' && ed.history.length) { ev.preventDefault(); line.value = ed.history[ed.history.length - 1]; refresh(); return; }
      if (ev.key !== 'Enter') return;
      ev.preventDefault();
      if (!ed.sel) { toast('Select the frame to start on first.', true); return; }
      const r = planLine(line.value);
      if (!r || r.error) { toast(r ? r.error : 'Nothing to write', true); return; }
      const clash = clashes(r.steps); // a warning: it's written, and stays marked on the timeline
      ed.history.push(line.value);
      const last = r.steps[r.steps.length - 1];
      ed.lastMove = { input: last.key, press: last.press };
      edit((frames) => combo.write(frames, r.steps)); // one undo step for the whole line
      toast(`Wrote ${r.steps.map((st) => st.input).join(' ')}${clash ? ` (warning: ${clash})` : ''}`);
      ed.preview = null;
      const fresh = $('.combo-line', insertRow);
      if (fresh) fresh.focus();
    });
    ed.problemsEl = el('div', { className: 'combo-problems' });
    ed.problemsEl.setAttribute('role', 'status');
    insertRow.append(picker, pickList, line, info, ed.problemsEl);
    recheck();
    refresh();
  }

  // ---- mixup options: with two or more, the script is a mixup (one option picked per rep, by weight). Each option is
  // a whole timeline; they share every frame up to where the options start (the green line), then go their own way.
  function selectTrack(k) { ed.track = k; ed.frames = ed.tracks[k].frames; renderTracks(); draw(); }

  // option names live with the CPU script's mixup names (used by grading: "when ... comes up")
  async function saveNames(names) {
    const sc = (d.json.scripts = d.json.scripts || {})[ed.key] = (d.json.scripts || {})[ed.key] || {};
    sc.mixup_names = [names];
    try {
      await api('/api/situation/meta', { method: 'POST', body: { path, variant: d.variant, cpu: { [ed.key]: { mixup_names: [names] } } } });
      if (d.onNamesChanged) d.onNamesChanged(ed.key, names);
    } catch (e) { toast(e.message, true); }
  }
  const currentNames = () => ed.tracks.map((_, k) => optionName(k));

  function renderTracks() {
    trackBar.replaceChildren();
    const many = ed.tracks.length > 1;
    if (!many && !ed.editable) return;
    if (many) {
      trackBar.append(el('span', { className: 'track-label', textContent: `Mixup: options start at frame ${ed.split}` }));
      ed.tracks.forEach((t, k) => {
        const name = optionName(k);
        const b = el('button', { className: 'tab', textContent: `${name || `Option ${k + 1}`}${t.weight === 0 ? ' (off)' : ''}`,
          title: 'Click to edit this option; double-click to rename it', onclick: () => selectTrack(k) });
        b.ondblclick = async () => {
          const v = prompt('Name this option (grading can say "when it comes up")', name || `Option ${k + 1}`);
          if (v == null) return;
          const names = currentNames();
          names[k] = v.trim();
          await saveNames(names);
          renderTracks();
          draw();
        };
        b.setAttribute('aria-selected', k === ed.track);
        trackBar.append(b);
      });
    }
    if (!ed.editable) return;
    trackBar.append(el('button', { className: 'button small', textContent: many ? 'Add an option' : 'Make a mixup',
      title: 'Select the frame where the options should start first. The new option is a copy of this one: change it from there on.',
      onclick: () => {
        if (!many && !ed.sel) { toast('Select the frame where the options should start, then press it again.', true); return; }
        ed.undo.push({ tracks: copyTracks(ed.tracks), track: ed.track, split: ed.split });
        if (!many || ed.sel) ed.split = ed.sel ? ed.sel[0] : ed.split;
        ed.tracks.push({ weight: 1, frames: ed.frames.slice() });
        ed.track = ed.tracks.length - 1;
        ed.frames = ed.tracks[ed.track].frames;
        writeTracks();
        toast(`Option ${ed.track + 1}: change any frame from ${ed.split} on.`);
      } }));
    if (!many) return;
    trackBar.append(el('button', { className: 'button small quiet', textContent: 'Start options here', title: 'Move the green line to the selected frame (no later than where the options first differ)', onclick: () => {
      if (!ed.sel) { toast('Select a frame first.', true); return; }
      const want = ed.sel[0];
      // later than now: every option takes this option's frames up to there (they're shared from then on)
      if (want > ed.split) {
        const differ = ed.tracks.some((t) => t.frames !== ed.frames && t.frames.slice(ed.split, want).some((x, i) => x !== ed.frames[ed.split + i]));
        if (differ && !confirm(`The other options differ from this one before frame ${want}. Give them this option's frames up to there?`)) return;
      }
      ed.undo.push({ tracks: copyTracks(ed.tracks), track: ed.track, split: ed.split });
      if (want > ed.split) {
        for (const t of ed.tracks) {
          if (t.frames === ed.frames) continue;
          for (let i = 0; i < want; ++i) t.frames[i] = i < ed.frames.length ? ed.frames[i] : 0;
        }
      }
      ed.split = want;
      writeTracks();
      if (ed.split !== ed.sel[0]) toast(`The options start at frame ${ed.split}: they already differ before frame ${ed.sel[0]}, or Eddienput can't split there.`);
    } }));
    const t = ed.tracks[ed.track];
    const w = el('input', { type: 'number', min: 0, className: 'num', value: t.weight, ariaLabel: 'How often this option comes up (weight; 0 = never)' });
    w.onchange = () => { t.weight = Math.max(0, Math.round(Number(w.value) || 0)); writeTracks(); };
    trackBar.append(el('label', { className: 'check', title: 'How often it comes up compared with the others. 0 = never (kept, but off)' }, 'Weight', w));
    trackBar.append(el('button', { className: 'button small quiet', textContent: 'Delete option', onclick: async () => {
      ed.undo.push({ tracks: copyTracks(ed.tracks), track: ed.track, split: ed.split });
      const names = currentNames();
      ed.tracks.splice(ed.track, 1);
      names.splice(ed.track, 1);
      ed.track = 0;
      writeTracks();
      if (names.some(Boolean)) await saveNames(ed.tracks.length > 1 ? names : []);
    } }));
  }


  // ---- drawing
  function css(name) { return getComputedStyle(document.documentElement).getPropertyValue(name).trim(); }
  function draw() {
    const inf = info(ed.key);
    const n = Math.max(ed.frames.length, inf.span) + 12;
    // with more than one option, a lane per option under the ruler: shared up to where the options start, then apart
    const lanes = ed.tracks.length > 1 ? ed.tracks.length : 0;
    const TOP = RULER + (lanes ? lanes * LANE + 6 : 0);
    ed.lanesTop = RULER; ed.lanes = lanes;
    const height = TOP + STATE_ROW + DIR_ROW + (ROWS.length - 1) * BTN_ROW + 6;
    const width = LABEL + n * CELL;
    const dpr = window.devicePixelRatio || 1;
    canvas.width = width * dpr; canvas.height = height * dpr;
    canvas.style.width = `${width}px`; canvas.style.height = `${height}px`;
    const g = canvas.getContext('2d');
    g.scale(dpr, dpr);
    const C = { panel: css('--panel'), line: css('--line'), text: css('--text'), muted: css('--muted'), raised: css('--raised'), error: css('--error') };
    g.fillStyle = C.panel; g.fillRect(0, 0, width, height);
    const x0 = LABEL;
    const xOf = (i) => x0 + i * CELL;

    // beyond the script: what "then" does when this character is the CPU
    if (ed.frames.length < n) { g.fillStyle = 'rgba(255,255,255,0.025)'; g.fillRect(xOf(ed.frames.length), RULER, (n - ed.frames.length) * CELL, height - RULER); }

    // ruler: every 10 frames (numbers under the takeover label are left out)
    g.font = `600 12px ${css('--display')}`;
    g.textBaseline = 'middle';
    const labelFrom = inf.takeover >= 0 ? xOf(inf.takeover) - 24 : Infinity, labelTo = labelFrom + 24 + 96;
    for (let i = 0; i < n; ++i) {
      if (i % 10 === 0) {
        g.fillStyle = C.line; g.fillRect(xOf(i), 0, 1, height);
        if (xOf(i) < labelFrom || xOf(i) > labelTo) { g.fillStyle = C.muted; g.fillText(String(i), xOf(i) + 3, RULER / 2); }
      }
    }

    // options: the frames before they start are shared by all of them (dimmed); a line where they start
    if (lanes) {
      const from = ed.split;
      g.fillStyle = 'rgba(0,0,0,0.28)'; g.fillRect(x0, TOP + STATE_ROW, from * CELL, height - TOP - STATE_ROW);
      g.fillStyle = css('--s'); g.fillRect(xOf(from) - 1, RULER, 2, height - RULER);
      g.font = `500 12px ${css('--body')}`; g.textBaseline = 'middle';
      ed.tracks.forEach((t, k) => {
        const y = RULER + 3 + k * LANE;
        const mine = k === ed.track;
        g.fillStyle = 'rgba(255,255,255,0.10)'; g.fillRect(x0, y + 3, from * CELL, LANE - 6); // shared
        g.fillStyle = mine ? css('--s') : 'rgba(255,255,255,0.28)';
        g.globalAlpha = t.weight === 0 ? 0.35 : 1;
        g.fillRect(xOf(from), y + 2, Math.max(1, t.frames.length - from) * CELL, LANE - 4);
        g.globalAlpha = 1;
        g.fillStyle = mine ? C.text : C.muted;
        const name = optionName(k);
        g.save(); g.beginPath(); g.rect(0, y, LABEL - 4, LANE); g.clip();
        g.fillText(name || `Option ${k + 1}`, 8, y + LANE / 2); g.restore();
      });
    }

    // the combo being typed: its inputs ghosted where they'll go, and each move's active frames (red) and when it can
    // act again (green) from the measured data
    if (ed.preview) {
      for (const st of ed.preview) {
        const first = st.press - st.frames.length + 1;
        g.fillStyle = 'rgba(77,140,240,0.28)'; g.fillRect(xOf(first), TOP + STATE_ROW, st.frames.length * CELL, height - TOP - STATE_ROW);
        const m = d.movedata && d.movedata[ed.key] && (d.movedata[ed.key].moves[st.key] || {})[st.ctx];
        if (m && m.valid) {
          const at = (raw) => xOf(st.press + raw - 1);
          g.fillStyle = 'rgba(255,90,90,0.35)';
          for (const [a, b] of m.raw.active) g.fillRect(at(a), TOP, (b - a + 1) * CELL, STATE_ROW);
          g.fillStyle = 'rgba(80,220,120,0.9)'; g.fillRect(at(m.raw.actionable), TOP, 2, STATE_ROW);
        }
      }
    }

    // moves pressed where they can't come out (the timeline check): their press frame in red
    recheck();
    if (ed.problems && ed.problems.length) {
      g.fillStyle = 'rgba(255,165,40,0.38)';
      for (const p of ed.problems) g.fillRect(xOf(p.press), RULER, CELL, height - RULER);
    }

    // selection, and how long it is (for measuring)
    const selInfo = $('[data-sel-info]', node);
    if (selInfo) selInfo.textContent = ed.sel ? (ed.sel[0] === ed.sel[1] ? `Frame ${ed.sel[0]}` : `Frames ${ed.sel[0]}-${ed.sel[1]}: ${ed.sel[1] - ed.sel[0] + 1} selected`) : '';
    if (ed.sel) {
      g.fillStyle = 'rgba(77,140,240,0.22)';
      g.fillRect(xOf(ed.sel[0]), RULER, (ed.sel[1] - ed.sel[0] + 1) * CELL, height - RULER);
    }

    // labels
    g.font = `500 13px ${css('--body')}`;
    g.fillStyle = C.muted;
    let y = TOP;
    g.fillText('State', 8, y + STATE_ROW / 2);
    y += STATE_ROW;
    const dirY = y;
    g.fillText('Direction', 8, y + DIR_ROW / 2);
    y += DIR_ROW;
    const btnY = y;
    ROWS.slice(1).forEach((r, k) => { g.fillStyle = r.color === '--dir' ? C.muted : css(r.color); g.fillText(r.key, 8, btnY + k * BTN_ROW + BTN_ROW / 2); });

    // recorded state names where they change
    g.font = `500 11px ${css('--body')}`;
    let last = null, segStart = 0, shade = false;
    const flush = (end) => {
      if (last == null) return;
      g.fillStyle = shade ? 'rgba(255,255,255,0.05)' : 'rgba(255,255,255,0.02)';
      g.fillRect(xOf(segStart), TOP + 2, (end - segStart) * CELL - 1, STATE_ROW - 4);
      g.save(); g.beginPath(); g.rect(xOf(segStart), TOP, (end - segStart) * CELL - 2, STATE_ROW); g.clip();
      g.fillStyle = C.muted; g.fillText(stateLabel(ed.key, last), xOf(segStart) + 3, TOP + STATE_ROW / 2);
      g.restore();
      shade = !shade;
    };
    for (let i = 0; i < n; ++i) {
      const st = inf.state(i) || null;
      if (st !== last) { flush(i); last = st; segStart = i; }
    }
    flush(n);

    // inputs; with "show the recording", the recording as outlines where it differs
    g.font = `700 14px ${css('--display')}`;
    g.textAlign = 'center';
    for (let i = 0; i < n; ++i) {
      const f = i < ed.frames.length ? ed.frames[i] : null;
      const r = showRec && inf.rec && i < inf.rec.length ? inf.rec[i] : null;
      const x = xOf(i);
      if (f !== null) {
        const pad = eddie.padOf(f);
        if (pad !== 5) {
          g.fillStyle = C.raised; g.fillRect(x + 1, dirY + 2, CELL - 2, DIR_ROW - 4);
          g.fillStyle = C.text; g.fillText(pad < 0 ? '?' : String(pad), x + CELL / 2, dirY + DIR_ROW / 2 + 1);
        }
        if (r !== null && (r & 0xf) !== (f & 0xf)) {
          // the recorded direction, faint, where the script differs
          const rp = eddie.padOf(r);
          if (rp !== 5 && rp > 0) { g.fillStyle = C.muted; g.globalAlpha = 0.45; g.fillText(String(rp), x + CELL / 2, dirY + DIR_ROW / 2 + 1); g.globalAlpha = 1; }
        }
      }
      ROWS.slice(1).forEach((row, k) => {
        const yy = btnY + k * BTN_ROW;
        const color = css(row.color);
        if (f !== null && (f & row.bit)) { g.fillStyle = color; g.fillRect(x + 1, yy + 2, CELL - 2, BTN_ROW - 4); }
        if (r !== null && (r & row.bit) && !(f !== null && (f & row.bit))) {
          g.strokeStyle = color; g.lineWidth = 1; g.strokeRect(x + 1.5, yy + 2.5, CELL - 3, BTN_ROW - 5);
        }
      });
    }
    g.textAlign = 'left';

    // where you take over, and where the script ends
    if (inf.takeover >= 0) {
      g.fillStyle = css('--k'); g.fillRect(xOf(inf.takeover) - 1, RULER - 4, 2, height - RULER + 4);
      g.font = `600 12px ${css('--display')}`; g.textBaseline = 'middle'; g.fillText(ed.takeover ? 'You take over' : 'No takeover', xOf(inf.takeover) + 4, RULER / 2);
    }
    g.fillStyle = C.muted; g.fillRect(xOf(ed.frames.length), RULER, 1, height - RULER);
    // where the situation ends (the rep resets just after)
    g.fillStyle = css('--h'); g.fillRect(xOf(inf.span) - 1, RULER - 4, 2, height - RULER + 4);
    g.font = `600 12px ${css('--display')}`; g.textBaseline = 'middle'; g.fillText('End', xOf(inf.span) + 4, RULER / 2);
  }

  // ---- mouse and keys
  const frameAt = (ev) => Math.max(0, Math.floor((ev.offsetX - LABEL) / CELL));
  let dragging = false;
  canvas.addEventListener('mousedown', (ev) => {
    // a click on an option's lane edits that option
    if (ed.lanes && ev.offsetY >= ed.lanesTop && ev.offsetY < ed.lanesTop + ed.lanes * LANE + 3) {
      const k = Math.floor((ev.offsetY - ed.lanesTop - 3) / LANE);
      if (k >= 0 && k < ed.tracks.length) selectTrack(k);
      return;
    }
    if (ev.offsetX < LABEL) return;
    const i = frameAt(ev);
    ed.anchor = ev.shiftKey && ed.sel ? ed.anchor : i;
    ed.sel = [Math.min(ed.anchor, i), Math.max(ed.anchor, i)];
    dragging = true;
    canvas.focus();
    draw();
  });
  canvas.addEventListener('mousemove', (ev) => {
    if (!dragging) return;
    const i = frameAt(ev);
    ed.sel = [Math.min(ed.anchor, i), Math.max(ed.anchor, i)];
    draw();
  });
  window.addEventListener('mouseup', () => { dragging = false; });

  const range = (fn) => edit((frames) => {
    const [a, b] = ed.sel;
    while (frames.length <= b) frames.push(0); // selecting past the end extends the script
    for (let i = a; i <= b; ++i) frames[i] = fn(frames[i]);
  });
  // ":" opens a little box over the timeline: a number (-5, 5, +12) moves the selection that many frames, Enter applies
  function moveBox() {
    const wrap = canvas.parentElement;
    const box = el('input', { className: 'move-box', type: 'text', placeholder: '±frames', spellcheck: false });
    box.setAttribute('aria-label', 'Move the selection by this many frames (Enter)');
    const left = LABEL + ed.sel[0] * CELL; // the box scrolls with the timeline
    box.style.left = `${left}px`;
    wrap.append(box);
    box.focus();
    const close = () => { box.remove(); canvas.focus(); };
    box.addEventListener('keydown', (e) => {
      if (e.key === 'Escape') { e.preventDefault(); close(); return; }
      if (e.key !== 'Enter') return;
      e.preventDefault();
      const n = /^\s*([+-]?\d+)\s*$/.exec(box.value);
      if (!n) { toast('Type a number of frames, like -5 or 5.', true); return; }
      const by = Math.max(-ed.sel[0], Number(n[1]));
      ed.sel = [ed.sel[0] + by, ed.sel[1] + by];
      ed.anchor = ed.sel[0];
      close();
      draw();
      reveal(ed.sel[1]);
      reveal(ed.sel[0]); // the start wins when the selection is wider than the screen
    });
    box.addEventListener('blur', () => setTimeout(() => box.isConnected && box.remove(), 0));
  }

  // scroll the timeline so frame i is on screen, with a few frames either side to see where it's going
  function reveal(i) {
    const wrap = canvas.parentElement;
    const margin = 4 * CELL;
    const a = LABEL + i * CELL, b = a + CELL;
    if (a - margin < wrap.scrollLeft) wrap.scrollLeft = Math.max(0, a - margin - (i < 10 ? LABEL : 0));
    else if (b + margin > wrap.scrollLeft + wrap.clientWidth) wrap.scrollLeft = b + margin - wrap.clientWidth;
  }

  canvas.addEventListener('keydown', (ev) => {
    if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 'z') { ev.preventDefault(); undo(); return; }
    if (!ed.sel) return;
    const key = ev.key;
    if (key === ':') { ev.preventDefault(); moveBox(); return; }
    if (key === 'ArrowLeft' || key === 'ArrowRight') {
      // a frame at a time, 10 with Ctrl; Shift moves the end of the selection instead
      ev.preventDefault();
      const step = (key === 'ArrowLeft' ? -1 : 1) * (ev.ctrlKey || ev.metaKey ? 10 : 1);
      if (ev.shiftKey) { ed.sel[1] = Math.max(ed.sel[0], ed.sel[1] + step); }
      else { const i = Math.max(0, ed.sel[0] + step); ed.sel = [i, i]; ed.anchor = i; }
      draw();
      reveal(ev.shiftKey ? ed.sel[1] : ed.sel[0]);
      return;
    }
    if (!ed.editable || ev.ctrlKey || ev.metaKey || ev.altKey) return; // Ctrl+S saves, it doesn't toggle S
    const digit = /^[1-9]$/.test(key) ? Number(key) : null;
    if (digit) {
      // a direction already on every selected frame clears it (back to neutral); 5 is neutral
      ev.preventDefault();
      const bits = eddie.dirBits(digit);
      const [a, b] = ed.sel;
      let all = digit !== 5;
      for (let i = a; i <= b; ++i) if (((ed.frames[i] || 0) & 0xf) !== bits) all = false;
      range((f) => (f & ~0xf) | (all ? 0 : bits));
      return;
    }
    if (key === 'Delete' || key === 'Backspace') { ev.preventDefault(); range(() => 0); return; }
    const bit = key === 'D' && ev.shiftKey ? 0x400
      : { p: 0x10, k: 0x20, s: 0x40, h: 0x80, d: 0x100, r: 0x800 }[key.toLowerCase()];
    if (bit) {
      ev.preventDefault();
      const [a, b] = ed.sel;
      let all = true;
      for (let i = a; i <= b; ++i) if (!(ed.frames[i] & bit)) all = false;
      range((f) => (all ? f & ~bit : f | bit));
    }
  });

  function undo() {
    if (!ed.undo.length) return;
    const u = ed.undo.pop();
    ed.tracks = u.tracks;
    ed.track = u.track;
    if (u.split != null) ed.split = u.split;
    writeTracks();
  }
  $('[data-undo]', node).onclick = undo;
  $('[data-insert]', node).onclick = () => { const at = ed.sel ? ed.sel[0] : ed.frames.length; edit((f) => f.splice(at, 0, 0)); };
  $('[data-remove]', node).onclick = () => { if (ed.sel) edit((f) => f.splice(ed.sel[0], ed.sel[1] - ed.sel[0] + 1)); ed.sel = null; draw(); };
  $('[data-trim]', node).onclick = () => { if (ed.sel) edit((f) => { f.length = Math.min(f.length, ed.sel[1] + 1); }); };

  text.addEventListener('input', () => { fromText(); dirty(); });
  // the original as it was recorded: this character's inputs on this option, and the tagged takeover, end, start
  // positions and tension (kept in as_recorded.tagged once edited; until then they're the current ones)
  $('[data-reset-rec]', node).onclick = () => {
    if (!rec) return;
    ed.undo.push({ tracks: copyTracks(ed.tracks), track: ed.track, split: ed.split });
    ed.tracks[ed.track] = { weight: ed.tracks[ed.track].weight, frames: rec[ed.key].slice() };
    const tagged = (d.json.as_recorded || {}).tagged;
    if (!d.variant) {
      const t = tagged || { lead_in: s.lead_in, length: s.length, takeover: s.takeover !== false };
      setTiming(t.lead_in, t.lead_in + t.length, t.takeover !== false);
    }
    if (tagged) setStart(tagged.positions || {}, tagged.meter || {});
    writeTracks();
    toast('The recording is back.');
  };
  const showBox = $('[data-show-rec]', node);
  showBox.checked = showRec;
  showBox.disabled = !rec;
  showBox.onchange = () => {
    showRec = showBox.checked;
    try { localStorage.setItem('showRecording', showRec ? '1' : '0'); } catch (e) { /* no storage */ }
    draw();
  };
  // Ctrl+S saves the script (anywhere on the page while this situation is open)
  if (state.saveKey) document.removeEventListener('keydown', state.saveKey);
  state.saveKey = (ev) => {
    if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 's') {
      ev.preventDefault();
      scriptSaver.flush();
    }
  };
  document.addEventListener('keydown', state.saveKey);

  // takeover and end (this variant's, or the original's) and whether anyone takes over; the start positions and
  // tension are shared by every variant. All save by themselves.
  const timing = $('[data-timing]', node), leadIn = $('[data-lead]', node), endIn = $('[data-end]', node);
  const takeBox = $('[data-takeover]', node);
  timing.hidden = false;
  function setTiming(lead, end, takeover) {
    leadIn.value = lead; endIn.value = end; takeBox.checked = takeover;
    timingChanged();
  }
  function timingChanged() {
    const lead = Math.max(0, Math.round(Number(leadIn.value) || 0));
    const end = Math.max(lead + 1, Math.round(Number(endIn.value) || 0));
    ed.lead = lead; ed.end = end; ed.takeover = takeBox.checked;
    leadIn.disabled = !ed.takeover;
    dirty();
    draw();
  }
  leadIn.oninput = timingChanged;
  endIn.oninput = timingChanged;
  takeBox.onchange = timingChanged;
  setTiming(ed.lead, ed.end, ed.takeover);

  // start positions: placed on the stage (the same picker as a new situation), not typed
  const posBtn = $('[data-set-pos]', node), posPanel = $('[data-pos-picker]', node);
  const placing = { x1: ed.pos.p1, x2: ed.pos.p2 };
  const picker = stagePicker(placing, (k) => s[k], () => { ed.pos.p1 = placing.x1; ed.pos.p2 = placing.x2; dirty(); });
  posPanel.replaceChildren(picker.node, el('p', { className: 'facts', textContent: 'Drag either character or pick a preset; it saves by itself. Moving them past each other turns both round.' }),
    el('button', { className: 'button small', textContent: 'Done', onclick: () => togglePicker(false) }));
  function togglePicker(open) {
    posPanel.hidden = !open;
    posBtn.setAttribute('aria-expanded', open);
    if (open) picker.draw();
  }
  posBtn.onclick = () => togglePicker(posPanel.hidden);
  // tension: shown as a percentage, kept as the game's 0-10000; an untouched box keeps the exact value
  const meterIn = { p1: $('[data-meter-p1]', node), p2: $('[data-meter-p2]', node) };
  for (const k of SIDE_KEYS) {
    $(`[data-meter-label-${k}]`, node).textContent = `${s[k]} (${k.toUpperCase()}) tension (%)`;
    meterIn[k].oninput = () => {
      ed.meter[k] = Math.round(Math.max(0, Math.min(100, Number(meterIn[k].value) || 0)) * 100);
      dirty();
    };
  }
  function setStart(pos, meter) {
    if (pos.p1 != null && pos.p2 != null) { placing.x1 = ed.pos.p1 = pos.p1; placing.x2 = ed.pos.p2 = pos.p2; picker.draw(); }
    for (const k of SIDE_KEYS) {
      if (meter[k] != null) ed.meter[k] = meter[k];
      meterIn[k].value = ed.meter[k] / 100;
    }
    dirty();
  }
  setStart(ed.pos, ed.meter);
  $('[data-lead-sel]', node).onclick = () => { if (ed.sel) { leadIn.value = ed.sel[0]; timingChanged(); } else toast('Select frames on the timeline first.', true); };
  $('[data-end-sel]', node).onclick = () => { if (ed.sel) { endIn.value = ed.sel[1] + 1; timingChanged(); } else toast('Select frames on the timeline first.', true); };
  thenSel.onchange = async () => {
    try {
      await api('/api/situation/meta', { method: 'POST', body: { path, variant: d.variant, cpu: { [ed.key]: { then: thenSel.value } } } });
      s.scripts[ed.key].then = thenSel.value;
      confirmLoaded(path, d.variant, `${s[ed.key]} as the CPU: ${thenSel.selectedOptions[0].textContent.toLowerCase()} after the script`);
    } catch (e) { toast(e.message, true); }
  };

  for (const key of SIDE_KEYS) {
    const tab = el('button', { textContent: `${s[key]} (${key.toUpperCase()})`, onclick: () => select(key) });
    tab.setAttribute('role', 'tab');
    tab.dataset.key = key;
    tabs.append(tab);
  }
  select(state.scriptTab[path] || 'p2');

  // for the grading editor: the selected frames as rep frames (rep frame f plays input frame f - 1), the move they
  // start (the recorded one on the untouched original; otherwise worked out from the inputs), and the mixup option
  return {
    selection() {
      if (!ed.sel) return null;
      const first = ed.sel[0] + 1, last = ed.sel[1] + 1;
      const side = ed.key; // p1 / p2
      const out = { side, first, last, action: null, inputs: null, option: null };
      if (!d.variant && d.context.length) {
        const at = (f) => { const row = d.context[f]; return row ? row[side] : null; };
        for (let f = first; f <= last && !out.action; ++f) if (at(f) && !at(f).startsWith('CmnAct')) out.action = at(f); // a move, if any
        if (!out.action) out.action = at(first);
      } else {
        out.inputs = guessMove(ed.frames, ed.sel[0], ed.sel[1], d.moves[side] || []);
      }
      if (ed.tracks.length > 1 && ed.sel[0] >= ed.split) out.option = { index: ed.track, name: optionName(ed.track) };
      return out;
    },
  };
}

// ---------------------------------------------------------------- a new situation from scratch

// walls at about +-1,600,000 (server.py STAGE_HALF); the strip shows the whole stage
const STAGE_HALF = 1550000, WALL = 1600000;

// The stage, to place both characters by dragging them (or a preset). p holds x1 / x2 (stage-relative, middle 0) and
// is changed in place; names(k) labels each one; changed() runs after every change. The facing arrows point at the
// other character.
function stagePicker(p, names, changed) {
  const W = 900, H = 120, M = 20;
  const canvas = el('canvas', { className: 'stage-strip', width: W, height: H, ariaLabel: 'Stage: drag the characters' });
  const xOf = (x) => M + ((x + WALL) / (2 * WALL)) * (W - 2 * M);
  const posOf = (px) => Math.round(((px - M) / (W - 2 * M) * 2 * WALL - WALL) / 1000) * 1000;
  function draw() {
    const g = canvas.getContext('2d');
    const css = (n) => getComputedStyle(document.documentElement).getPropertyValue(n).trim();
    g.fillStyle = css('--panel'); g.fillRect(0, 0, W, H);
    g.fillStyle = css('--raised'); g.fillRect(M, H - 30, W - 2 * M, 4);
    g.fillStyle = css('--muted'); g.fillRect(M, 10, 2, H - 30); g.fillRect(W - M - 2, 10, 2, H - 30);
    g.fillRect(xOf(0), H - 36, 1, 16);
    g.font = `500 12px ${css('--body')}`; g.textAlign = 'center';
    g.fillText('wall', M + 14, H - 8); g.fillText('wall', W - M - 14, H - 8); g.fillText('middle', xOf(0), H - 8);
    const close = Math.abs(xOf(p.x1) - xOf(p.x2)) < 110; // labels one above the other, so they don't overlap
    for (const [k, x, color] of [['p1', p.x1, css('--k')], ['p2', p.x2, css('--h')]]) {
      const cx = xOf(x);
      g.fillStyle = color; g.fillRect(cx - 9, H - 74, 18, 44);
      g.fillStyle = css('--text'); g.font = `600 13px ${css('--display')}`;
      g.fillText(`${k.toUpperCase()} ${names(k)}`, Math.max(M + 40, Math.min(W - M - 40, cx)), close && k === 'p2' ? H - 100 : H - 82);
      const other = k === 'p1' ? p.x2 : p.x1;
      g.fillText(other > x ? '>' : '<', cx, H - 48);
    }
    g.textAlign = 'left';
  }
  const place = (k, x) => {
    x = Math.max(-STAGE_HALF, Math.min(STAGE_HALF, x));
    if (x === p[k === 'x1' ? 'x2' : 'x1']) return; // not on the same spot
    p[k] = x;
    draw();
    changed();
  };
  // pointer capture: the drag follows the mouse outside the canvas, and nothing is left listening afterwards
  let drag = null;
  const at = (ev) => { const r = canvas.getBoundingClientRect(); return (ev.clientX - r.left) * (W / r.width); };
  canvas.addEventListener('pointerdown', (ev) => {
    const x = at(ev);
    drag = Math.abs(x - xOf(p.x1)) <= Math.abs(x - xOf(p.x2)) ? 'x1' : 'x2';
    canvas.setPointerCapture(ev.pointerId);
    place(drag, posOf(x));
  });
  canvas.addEventListener('pointermove', (ev) => { if (drag) place(drag, posOf(at(ev))); });
  const stop = () => { drag = null; };
  canvas.addEventListener('pointerup', stop);
  canvas.addEventListener('pointercancel', stop);
  const presets = el('div', { className: 'presets' },
    ...[['Round start', -252000, 252000], ['P1 in the corner', -1450000, -1180000], ['P2 in the corner', 1180000, 1450000], ['Close, mid screen', -80000, 80000]]
      .map(([label, a, b]) => el('button', { className: 'button small quiet', textContent: label, onclick: () => { p.x1 = a; p.x2 = b; draw(); changed(); } })));
  draw();
  return { node: el('div', { className: 'stage-picker' }, canvas, presets), draw };
}

function newSituation(you, opp) {
  state.selected = null;
  renderSide();
  const chars = (state.lib.characters || []).map((c) => c.name);
  const p = { p1: you || chars[0], p2: opp || you || chars[0], x1: -252000, x2: 252000 };
  const picker = stagePicker(p, (k) => p[k], () => {});
  const charSelect = (key) => {
    const sel = el('select', { ariaLabel: key.toUpperCase() });
    for (const n of chars) sel.append(el('option', { value: n, textContent: n }));
    sel.value = p[key];
    sel.onchange = () => { p[key] = sel.value; picker.draw(); };
    return sel;
  };
  const length = el('input', { type: 'number', className: 'num', min: 0.1, step: 0.1, value: 3, ariaLabel: 'Length in seconds' });
  const tension = el('input', { type: 'number', className: 'num', min: 0, max: 100, value: 0, ariaLabel: 'Tension percent' });
  const create = el('button', { className: 'button primary', textContent: 'Create', onclick: async () => {
    try {
      const sum = await api('/api/situation/new', { method: 'POST', body: {
        p1: p.p1, p2: p.p2, x1: p.x1, x2: p.x2,
        length: Math.max(1, Math.round((Number(length.value) || 3) * 60)),
        tension: Math.round(Math.max(0, Math.min(100, Number(tension.value) || 0)) * 100) } });
      toast('Made. Write the scripts below, then Play ingame.');
      await loadLibrary(sum.path);
    } catch (e) { toast(e.message, true); }
  } });
  $('#main').replaceChildren(el('section', { className: 'detail new-situation' },
    el('h2', { textContent: 'New situation' }),
    el('p', { className: 'facts', textContent: 'Both characters start standing where you put them, facing each other. Then write what each one does in their scripts.' }),
    el('div', { className: 'fields-row' }, el('label', { className: 'field' }, 'P1', charSelect('p1')), el('label', { className: 'field' }, 'P2', charSelect('p2'))),
    picker.node,
    el('div', { className: 'fields-row' },
      el('label', { className: 'field' }, 'Length (seconds)', length), el('label', { className: 'field' }, 'Tension (%)', tension)),
    el('div', { className: 'save-row' }, create)));
}

// ---------------------------------------------------------------- decks

// a deck item's name: the situation, or "situation - variant" for "path#id"
function itemName(s, key) {
  const vid = key.split('#')[1];
  const v = vid && (s.variants || []).find((x) => x.id === vid);
  return vid ? `${s.name} - ${v ? v.name : `${vid} (missing)`}` : s.name;
}

async function newDeck() {
  const name = prompt('Name the deck', 'New deck');
  if (!name) return;
  try {
    const deck = await api('/api/deck', { method: 'POST', body: { name, situations: [] } });
    await loadLibrary(deck.file);
  } catch (e) { toast(e.message, true); }
}

function openDeck(file) {
  const deck = state.lib.decks.find((x) => x.file === file);
  if (!deck) return;
  const node = $('#tpl-deck').content.firstElementChild.cloneNode(true);
  $('#main').replaceChildren(node);
  const name = $('.name', node);
  name.value = deck.name;
  let items = deck.situations.slice();
  const byPath = Object.fromEntries(state.lib.situations.map((s) => [s.path, s]));
  const stateLine = $('[data-state]', node);
  // the deck saves by itself
  const deckSaver = autosaver(async () => {
    await api('/api/deck', { method: 'POST', body: { file, name: name.value.trim() || deck.name, situations: items } });
    await refreshLibrary();
    return 'Saved';
  }, statusLine(stateLine));
  const changed = () => deckSaver.schedule();
  name.addEventListener('input', changed);

  function render() {
    const ol = $('[data-items]', node);
    ol.replaceChildren();
    if (!items.length) ol.append(el('li', {}, el('span', { textContent: 'Empty. Add situations below.' })));
    items.forEach((p, i) => {
      const s = byPath[p.split('#')[0]];
      ol.append(el('li', {},
        el('span', { textContent: s ? itemName(s, p) : `${p} (missing)` }),
        el('small', { textContent: s ? `${s.p1} vs ${s.p2}` : '' }),
        el('button', { className: 'button small', textContent: 'Play', disabled: !s, title: 'Load it in the game (training mode)', onclick: () => playInGame(p.split('#')[0], p.split('#')[1] || '') }),
        el('button', { className: 'button small', textContent: 'Up', disabled: i === 0, onclick: () => { [items[i - 1], items[i]] = [items[i], items[i - 1]]; changed(); render(); } }),
        el('button', { className: 'button small', textContent: 'Down', disabled: i === items.length - 1, onclick: () => { [items[i + 1], items[i]] = [items[i], items[i + 1]]; changed(); render(); } }),
        el('button', { className: 'button small quiet', textContent: 'Remove', onclick: () => { items.splice(i, 1); changed(); render(); } })));
    });
    const add = $('[data-add]', node);
    add.replaceChildren();
    // every situation and variant matching the search (a variant is "path#id")
    const q = $('#search').value.trim().toLowerCase();
    const candidates = [];
    for (const s of state.lib.situations) {
      if (q && !matchesSearch(s, q)) continue;
      for (const key of [s.path, ...(s.variants || []).map((v) => `${s.path}#${v.id}`)]) if (!items.includes(key)) candidates.push([s, key]);
    }
    if (!candidates.length) add.append(el('li', {}, el('span', { textContent: 'Every situation matching the search is already in this deck.' })));
    for (const [s, key] of candidates) {
      add.append(el('li', {},
        el('span', { textContent: itemName(s, key) }),
        el('small', { textContent: `${s.p1} vs ${s.p2}` }),
        el('button', { className: 'button small', textContent: 'Add', onclick: () => { items.push(key); changed(); render(); } })));
    }
  }
  render();
  state.renderDeck = render;

  $('[data-delete]', node).onclick = async () => {
    if (!confirm(`Delete the deck "${deck.name}"? The situations in it stay in the library.`)) return;
    try {
      await api('/api/deck/delete', { method: 'POST', body: { file } });
      state.selected = null;
      $('#main').replaceChildren(EMPTY.cloneNode(true));
      loadLibrary();
    } catch (e) { toast(e.message, true); }
  };
}

// ---------------------------------------------------------------- wiring

$('#tab-situations').onclick = () => { state.tab = 'situations'; renderSide(); };
$('#tab-decks').onclick = () => { state.tab = 'decks'; renderSide(); };
for (const id of ['#search']) {
  $(id).addEventListener('input', () => {
    renderSide();
    if (state.tab === 'decks' && state.renderDeck && $('[data-add]')) state.renderDeck();
  });
}
$('#import').addEventListener('change', async (ev) => {
  const file = ev.target.files[0];
  ev.target.value = '';
  if (!file) return;
  try {
    const res = await api('/api/import', { method: 'POST', raw: await file.arrayBuffer() });
    toast('Imported');
    state.tab = 'situations';
    await loadLibrary(res.path);
  } catch (e) { toast(`Import failed: ${e.message}`, true); }
});
window.addEventListener('beforeunload', (ev) => {
  const t = $('[data-text]');
  if (state.savers.some((s) => s.pending())) { flushSavers(); ev.preventDefault(); ev.returnValue = ''; }
});

loadLibrary();
