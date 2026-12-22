// Drill grading editor (StriveFrameData/include/grading.h describes the conditions). The app edits and checks them;
// the mod grades each rep and says PASS / FAIL in game (reps aren't saved). Situations are neutral: conditions are kept per
// character you practise as (situation.json practise -> p1 / p2), and mixup names per script (scripts -> p1 / p2), so
// the conditions for practising as P1 name the options in P2's script.
'use strict';

const EVENTS = [
  ['blocked', 'Blocked'], ['hit', 'Hit'], ['whiff', 'Whiffed'], ['move', 'Move started'], ['active', 'Move active'],
  ['dash', 'Dash'], ['backdash', 'Backdash'], ['jump', 'Jump'], ['air_jump', 'Air jump'], ['airdash', 'Airdash'],
  ['air_backdash', 'Air backdash'], ['land', 'Landing'], ['knockdown', 'Knockdown'], ['wakeup', 'Wakeup'],
  ['burst', 'Burst'], ['rc', 'Roman Cancel'],
];
const CONTACT = new Set(['hit', 'blocked', 'whiff', 'move', 'active']);

const otherSide = (k) => (k === 'p1' ? 'p2' : 'p1');

// a character's script mixups: option counts per mixup
function mixupsOf(d, key) {
  try {
    return eddie.parse(d.scripts[key] || '').parts.filter((p) => p.length > 1).map((p) => p.length);
  } catch (e) {
    return [];
  }
}

// what people read for an action of one character (p1 / p2): "NmlAtk5CFar" -> "f.S", "ELP_Special4" -> "Bomb-Bomb
// Chocolat 214H", or the action itself
function notationOf(d, key, action) {
  const t = (d.actions[key] || {})[action];
  return t && t.label ? t.label : t && t.notation ? t.notation : action;
}

// a character's move (by input) from the server's move list: {input, label, type, actions}
function moveOf(d, key, input) {
  return (d.moves[key] || []).find((m) => m.input === input) || null;
}

// the same words as grading::describe in the mod; with the CPU character's name, "Elphelt's attack blocked"
function describeCondition(c, opponent = '') {
  const who = c.attacker === 'you' ? 'your ' : c.attacker === 'opponent' ? `${opponent || 'opponent'}'s ` : '';
  const move = c.move && c.move !== 'any' ? c.move : (c.actions && c.actions.length ? c.actions[0] : '');
  let what;
  if (c.event === 'hit') what = `${who}${move || 'attack'} ${/Throw(?![A-Za-z0-9_])/.test(move) ? 'connects' : 'hits'}`;
  else if (c.event === 'blocked') what = `${who}${move || 'attack'} blocked`;
  else if (c.event === 'whiff') what = `${who}${move || 'attack'} whiffs`;
  else what = `${who}${c.event}${move ? ` ${move}` : ''}`;
  if (c.stance) what += ` ${c.stance}`;
  if (c.hit) what += ` (hit ${c.hit})`;
  if (c.counter === true) what += ' on counter hit';
  if (c.counter === false) what += ' (not counter hit)';
  if (c.not) what = `not: ${what}`;
  const from = c.from || 'takeover';
  const fromText = from.startsWith('option:') ? `option ${from.slice(7)}` : from.startsWith('mixup:') ? `mixup ${from.slice(6)}` : from;
  if (c.within) what += `, ${c.within[0]}-${c.within[1]}f after ${fromText}`;
  else if (from !== 'takeover') what += `, after ${fromText}`;
  return what;
}

function setupGrading(node, d, path, timeline) {
  const box = $('[data-grading]', node);
  const list = $('[data-conditions]', node), namesBox = $('[data-mixup-names]', node);
  const stateText = $('[data-grading-state]', node);
  const s = d.summary;
  const practise = d.json.practise || {}, scriptsJson = d.json.scripts || {};
  const g = {
    me: d.practise_default || 'p1', // the character you practised as most recently (settings.json), else P1
    conds: { p1: JSON.parse(JSON.stringify((practise.p1 || {}).success || [])), p2: JSON.parse(JSON.stringify((practise.p2 || {}).success || [])) },
    mixups: { p1: mixupsOf(d, 'p1'), p2: mixupsOf(d, 'p2') },
    names: {},
    open: new Set(), // conditions showing the extra fields
  };
  for (const k of ['p1', 'p2']) {
    g.names[k] = g.mixups[k].map((n, m) => Array.from({ length: n }, (_, o) => (((scriptsJson[k] || {}).mixup_names || [])[m] || [])[o] || ''));
  }
  // the CPU is the other character: its script's mixups are the ones conditions talk about
  const cpu = () => otherSide(g.me);
  const keyFor = (attacker) => (attacker === 'you' ? g.me : cpu());
  // conditions and option names save by themselves
  const gradingSaver = autosaver(async () => {
    await api('/api/situation/meta', {
      method: 'POST',
      body: { path, variant: d.variant, cpu: { p1: { mixup_names: g.names.p1 }, p2: { mixup_names: g.names.p2 } },
              practise: { p1: { success: g.conds.p1 }, p2: { success: g.conds.p2 } } },
    });
    d.json.practise = { p1: { success: JSON.parse(JSON.stringify(g.conds.p1)) }, p2: { success: JSON.parse(JSON.stringify(g.conds.p2)) } };
    await refreshLibrary();
    confirmLoaded(path, d.variant, 'Saved', statusLine(stateText));
    return 'Saved';
  }, statusLine(stateText));
  const dirty = () => gradingSaver.schedule();

  // practise as P1 / P2
  const practiseRow = $('[data-practise]', node);
  function renderPractise() {
    practiseRow.replaceChildren(el('span', { className: 'practise-label', textContent: 'Conditions when you practise as' }));
    for (const k of ['p1', 'p2']) {
      const b = el('button', { textContent: `${s[k]} (${k.toUpperCase()})`, onclick: () => { g.me = k; renderNames(); render(); renderPractise(); } });
      b.setAttribute('role', 'tab');
      b.setAttribute('aria-selected', g.me === k);
      const n = g.conds[k].length;
      if (n) b.append(el('small', { textContent: ` ${n}` }));
      practiseRow.append(b);
    }
  }

  // ---- mixup option names
  function renderNames() {
    namesBox.replaceChildren();
    const k = cpu(), mixups = g.mixups[k];
    if (!mixups.length) return;
    namesBox.append(el('p', { className: 'facts', textContent: `Name the mixup options in ${s[k]}'s script to grade against them ("when the overhead comes, block standing").` }));
    mixups.forEach((n, m) => {
      const row = el('div', { className: 'mixup-row' }, el('span', { textContent: `${s[k]} mixup ${m + 1}` }));
      for (let o = 0; o < n; ++o) {
        const input = el('input', { value: g.names[k][m][o], placeholder: `option ${o + 1}`, ariaLabel: `Mixup ${m + 1} option ${o + 1} name` });
        input.oninput = () => { g.names[k][m][o] = input.value.trim(); dirty(); render(); };
        row.append(input);
      }
      namesBox.append(row);
    });
  }

  // ---- conditions
  const optionNames = () => g.names[cpu()].flat().filter(Boolean);

  function select(options, value, onchange, label) {
    const s = el('select', { ariaLabel: label });
    for (const [v, text] of options) s.append(el('option', { value: v, textContent: text }));
    s.value = value;
    s.onchange = () => { onchange(s.value); dirty(); render(); };
    return s;
  }
  function number(value, onchange, label, placeholder = '') {
    const i = el('input', { type: 'number', min: 0, value: value ?? '', placeholder, className: 'num', ariaLabel: label });
    i.onchange = () => { onchange(i.value === '' ? null : Math.max(0, Math.round(Number(i.value)))); dirty(); render(); };
    return i;
  }

  // the characters a condition's move can belong to: the attacker's, or both
  const keysFor = (c) => (c.attacker ? [keyFor(c.attacker)] : [g.me, cpu()]);

  // conditions saved before moves were picked by input: give them inputs from the actions' names
  function upgrade(c) {
    if (c.inputs || !c.actions || !c.actions.length) return;
    const inputs = [];
    for (const a of c.actions) {
      for (const k of keysFor(c)) {
        const t = (d.actions[k] || {})[a];
        if (t && t.notation && !inputs.includes(t.notation)) inputs.push(t.notation);
      }
    }
    if (inputs.length) c.inputs = inputs;
  }

  // the inputs picked -> the action names the mod matches, and the label people read
  function setMove(c) {
    if (!c.inputs || !c.inputs.length) {
      delete c.inputs; delete c.actions; delete c.move;
      return;
    }
    const actions = new Set(), labels = [];
    for (const inp of c.inputs) {
      let label = inp;
      for (const k of keysFor(c)) {
        const m = moveOf(d, k, inp);
        if (!m) continue;
        label = m.label;
        for (const a of m.actions) actions.add(a);
      }
      labels.push(label);
    }
    c.actions = [...actions];
    c.move = labels.join(' / ');
    if (isThrow(c) && !['hit', 'whiff'].includes(c.event)) { c.event = 'hit'; delete c.stance; }
  }

  // a throw can't be blocked: it connects (a hit) or it whiffs
  function isThrow(c) {
    return (c.inputs || []).length > 0 && c.inputs.every((inp) => /Throw(?![A-Za-z0-9_])/.test(((keysFor(c).map((k) => moveOf(d, k, inp)).find(Boolean)) || {}).label || ''));
  }

  // inputs whose action no recording has shown yet: the mod can't recognise them
  function unknownMoves(c) {
    return (c.inputs || []).filter((inp) => !keysFor(c).some((k) => { const m = moveOf(d, k, inp); return m && m.actions.length; }));
  }

  // a search box over every move of the condition's character(s)
  function movePicker(c) {
    const keys = keysFor(c);
    const id = `moves-${Math.random().toString(36).slice(2)}`;
    const list = el('datalist', { id });
    const byLabel = new Map();
    for (const k of keys) {
      for (const m of d.moves[k] || []) {
        if ((c.inputs || []).includes(m.input)) continue;
        const label = keys.length > 1 ? `${m.label} (${s[k]})` : m.label;
        byLabel.set(label, m.input);
        list.append(el('option', { value: label }));
      }
    }
    const input = el('input', { type: 'search', placeholder: (c.inputs || []).length ? 'or another move...' : 'Any move: search to pick one', className: 'move-search' });
    input.setAttribute('list', id);
    input.setAttribute('aria-label', 'Search moves');
    const pick = () => {
      const v = byLabel.get(input.value);
      if (!v || (c.inputs || []).includes(v)) return;
      c.inputs = [...(c.inputs || []), v];
      setMove(c);
      dirty();
      render();
    };
    input.addEventListener('change', pick);
    input.addEventListener('input', () => { if (byLabel.has(input.value)) pick(); });
    return el('span', { className: 'move-picker' }, input, list);
  }

  function conditionRow(c, i) {
    const row = el('div', { className: 'cond' });
    const head = el('div', { className: 'cond-head' },
      el('span', { className: 'cond-n', textContent: String(i + 1) }),
      el('span', { className: 'cond-desc', textContent: c.label || describeCondition(c, s[cpu()]) }));
    const list = g.conds[g.me];
    const up = el('button', { className: 'button small quiet', textContent: 'Up', disabled: i === 0, onclick: () => { [list[i - 1], list[i]] = [list[i], list[i - 1]]; dirty(); render(); } });
    const down = el('button', { className: 'button small quiet', textContent: 'Down', disabled: i === list.length - 1, onclick: () => { [list[i + 1], list[i]] = [list[i], list[i + 1]]; dirty(); render(); } });
    const del = el('button', { className: 'button small quiet', textContent: 'Remove', onclick: () => { list.splice(i, 1); dirty(); render(); renderPractise(); } });
    head.append(up, down, del);
    row.append(head);

    upgrade(c);
    const f = el('div', { className: 'cond-fields' });
    const more = el('div', { className: 'cond-fields' });
    const field = (label, ...kids) => f.append(el('label', { className: 'cf' }, el('span', { textContent: label }), ...kids));
    const extra = (label, ...kids) => more.append(el('label', { className: 'cf' }, el('span', { textContent: label }), ...kids));

    // the first line reads as a sentence: WHO's MOVE should (not) EVENT, e.g. "Johnny's Deal 236S should be blocked"
    const contact = CONTACT.has(c.event);
    const sentence = el('div', { className: 'cond-sentence' });
    const poss = contact ? "'s" : '';
    sentence.append(select([['opponent', `${s[cpu()]}${poss}`], ['you', contact ? `Your (${s[g.me]}'s)` : `You (${s[g.me]})`], ['', contact ? "Anyone's" : 'Anyone']],
      c.attacker || '', (v) => { if (v) c.attacker = v; else delete c.attacker; setMove(c); }, 'Who does it'));
    if (contact) {
      const chips = el('span', { className: 'chips' });
      for (const inp of c.inputs || []) {
        const k = keysFor(c).find((x) => moveOf(d, x, inp));
        const m = k ? moveOf(d, k, inp) : null;
        chips.append(el('span', { className: 'chip' }, m ? m.label : inp,
          el('button', { textContent: '×', ariaLabel: `Remove ${inp}`, onclick: (ev) => { ev.preventDefault(); c.inputs = c.inputs.filter((x) => x !== inp); setMove(c); dirty(); render(); } })));
      }
      sentence.append(chips, movePicker(c));
    }
    // "not" is a word you click: faded when off, red and underlined when on
    const not = el('button', { className: 'not-word', textContent: 'not', title: c.not ? 'Click: it should happen' : "Click: it shouldn't happen" });
    not.setAttribute('aria-pressed', String(!!c.not));
    not.onclick = (ev) => { ev.preventDefault(); if (c.not) delete c.not; else { c.not = true; delete c.name; } dirty(); render(); };
    sentence.append(el('span', { className: 'word', textContent: 'should' }), not);
    const throwMove = contact && isThrow(c);
    sentence.append(select(throwMove ? [['hit', 'connect'], ['whiff', 'whiff']] : EVENTS, c.event || 'blocked', (v) => { c.event = v; if (v !== 'blocked') delete c.stance; if (v !== 'hit') delete c.counter; if (!CONTACT.has(v)) { delete c.inputs; setMove(c); } }, 'What happens'));
    f.append(sentence);
    if (contact) {
      const unknown = unknownMoves(c);
      if (unknown.length) {
        f.append(el('p', { className: 'cond-warn', textContent: `Not seen in a recording yet, so the game can't recognise it: ${unknown.join(', ')}. Record or tag a situation where it's used and it's picked up.` }));
      }
    }

    const mixups = g.mixups[cpu()];
    const whens = [['', 'Always']];
    mixups.forEach((n, m) => {
      for (let o = 0; o < n; ++o) {
        const name = g.names[cpu()][m][o];
        whens.push([name ? `name:${name}` : `${m + 1}:${o + 1}`, name ? `When "${name}" comes up` : `When mixup ${m + 1} picks option ${o + 1}`]);
      }
    });
    const whenValue = !c.when ? '' : typeof c.when.option === 'string' ? `name:${c.when.option}` : `${c.when.mixup || 1}:${c.when.option}`;
    if (whens.length > 1 || c.when) {
      field('Applies', select(whens, whenValue, (v) => {
        if (!v) delete c.when;
        else if (v.startsWith('name:')) c.when = { option: v.slice(5) };
        else { const [m, o] = v.split(':').map(Number); c.when = { mixup: m, option: o }; }
      }, 'When it applies'));
    }

    // the rest behind the arrow
    if (c.event === 'blocked') extra('Stance', select([['', 'Any'], ['standing', 'Standing'], ['crouching', 'Crouching'], ['air', 'Air']], c.stance || '', (v) => { if (v) c.stance = v; else delete c.stance; }, 'Guard stance'));
    if (c.event === 'hit' || c.event === 'blocked') extra('Hit no.', number(c.hit, (v) => { if (v) c.hit = v; else delete c.hit; }, 'Hit number', 'any'));
    if (c.event === 'hit') extra('Counter', select([['', 'Either'], ['yes', 'Counter hit'], ['no', 'Not counter']], c.counter === true ? 'yes' : c.counter === false ? 'no' : '', (v) => { if (v) c.counter = v === 'yes'; else delete c.counter; }, 'Counter hit'));
    const lo = c.within ? c.within[0] : null, hi = c.within ? c.within[1] : null;
    const setWindow = (a, b) => { if (a == null && b == null) delete c.within; else c.within = [a ?? 0, Math.max(a ?? 0, b ?? (a ?? 0))]; };
    extra('Frames', number(lo, (v) => setWindow(v, hi), 'Window first frame', 'from'), el('span', { textContent: 'to' }), number(hi, (v) => setWindow(lo, v), 'Window last frame', 'end'));
    const anchors = [['takeover', 'Takeover'], ['start', 'Rep start']];
    mixups.forEach((_, m) => anchors.push([`mixup:${m + 1}`, `Mixup ${m + 1} starts`]));
    for (const n of optionNames()) anchors.push([`option:${n}`, `Option "${n}" starts`]);
    for (const earlier of g.conds[g.me].slice(0, i)) if (earlier.name) anchors.push([earlier.name, `"${earlier.name}" happens`]);
    extra('Counting from', select(anchors, c.from || 'takeover', (v) => { if (v === 'takeover') delete c.from; else c.from = v; }, 'Anchor'));
    const label = el('input', { value: c.label || '', placeholder: describeCondition(c, s[cpu()]), className: 'wide' });
    label.oninput = () => { if (label.value.trim()) c.label = label.value.trim(); else delete c.label; dirty(); $('.cond-desc', row).textContent = c.label || describeCondition(c, s[cpu()]); };
    extra('Shown in game as', label);
    if (!c.not) {
      const name = el('input', { value: c.name || '', placeholder: 'optional', className: 'short' });
      name.title = 'Give this condition a name and later conditions can count their frames from the moment it happens ("Counting from").';
      name.onchange = () => { const v = name.value.trim().replace(/[^A-Za-z0-9_-]/g, ''); if (v) c.name = v; else delete c.name; dirty(); render(); };
      extra('Anchor name', name);
    }
    const open = g.open.has(c);
    const toggle = el('button', { className: 'more-toggle', textContent: open ? '▾ Less' : '▸ More', ariaExpanded: String(open) });
    toggle.onclick = (ev) => { ev.preventDefault(); if (g.open.has(c)) g.open.delete(c); else g.open.add(c); render(); };
    more.hidden = !open; // .cond-fields[hidden] keeps it hidden (the flex display would show it otherwise)
    f.append(toggle);
    row.append(f, more);
    return row;

  }

  function render() {
    list.replaceChildren();
    if (!g.conds[g.me].length) list.append(el('p', { className: 'facts', textContent: `No conditions: reps as ${s[g.me]} are not graded.` }));
    g.conds[g.me].forEach((c, i) => list.append(conditionRow(c, i)));
  }

  $('[data-add-cond]', node).onclick = () => {
    g.conds[g.me].push({ event: 'blocked', attacker: 'opponent' });
    dirty();
    render();
    renderPractise();
  };
  $('[data-from-timeline]', node).onclick = () => {
    const sel = timeline && timeline.selection();
    if (!sel) { toast('Select frames on the timeline first (drag across them).', true); return; }
    // the CPU's move: block it; your move: it hits. Window = the selected frames, counted from takeover
    const attacker = sel.side === g.me ? 'you' : 'opponent';
    const c = { event: attacker === 'opponent' ? 'blocked' : 'hit', attacker };
    if (sel.inputs && sel.inputs.length) c.inputs = sel.inputs;
    else if (sel.action && sel.action !== 'CmnActStand') {
      const t = (d.actions[sel.side] || {})[sel.action];
      if (t && t.notation) c.inputs = [t.notation];
      else c.actions = [sel.action]; // no name yet: match the recorded action itself
    }
    const takeover = d.summary.lead_in + 1;
    if (sel.first >= takeover) c.within = [sel.first - takeover, sel.last - takeover];
    else { c.from = 'start'; c.within = [sel.first, sel.last]; }
    // frames on one of the CPU's mixup options: the condition applies when that option comes up
    if (sel.option && sel.side === cpu()) c.when = sel.option.name ? { option: sel.option.name } : { mixup: 1, option: sel.option.index + 1 };
    if (c.inputs) setMove(c);
    g.conds[g.me].push(c);
    dirty();
    render();
    renderPractise();
    toast(`Added to the conditions as ${s[g.me]}: check the event and window`);
  };
  // a script saved: its mixups (and so the options grading can name) may have changed
  d.onScriptSaved = () => {
    for (const k of ['p1', 'p2']) {
      g.mixups[k] = mixupsOf(d, k);
      const saved = (((d.json.scripts || {})[k] || {}).mixup_names) || [];
      g.names[k] = g.mixups[k].map((n, m) => Array.from({ length: n }, (_, o) => ((g.names[k][m] || saved[m] || [])[o]) || ''));
    }
    renderNames();
    render();
  };

  // an option renamed on the timeline (the CPU script's mixup names)
  d.onNamesChanged = (k, names) => {
    if (!g.names[k] || !g.names[k][0]) return;
    names.forEach((n, o) => { if (o < g.names[k][0].length) g.names[k][0][o] = n || ''; });
    renderNames();
    render();
  };

  box.hidden = false;
  renderPractise();
  renderNames();
  render();
}
