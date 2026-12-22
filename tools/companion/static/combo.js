// Combo console: numpad combo notation -> input frames on the timeline. Cancels come from the character's move file
// (tools/companion/data/moves, tested by hand: movefile.py), link timing from the measured frame data
// (tools/movedata, StriveFrameData/include/moveprobe.h). A move's "input" in the move file is what gets written.
//
//   6P > 2K xx 236S        > link: the next move as soon as it can come out (a gatling if there is one, else once the
//                            move before it recovers); xx cancel: on the first frame of the cancel window (refused if
//                            the move can't cancel into it)
//   5K(block) > 2D         after a move, (hit) (block) (whiff) says what happens to it; without one, the line's default
//   dl5 2D, 5K > dl3 2D    wait that many frames more than the earliest (alone at the start: before the first move)
//   dash  66  jc  dc  RC   dash macro (the Dash button), dash by double tap, jump cancel, dash cancel, Roman Cancel
//                            (xx RC: on the frame the move connects, or its first active frame)
//   9 8 7                  jump forward / up / back
//   214S~K or 214S ~K      a special's follow-up
// A move with no measured data can't time what comes after it: the next step needs a dl (counted from its press).
// Everything is written from the selected frame on, over what was there.
'use strict';

const combo = (() => {
  const DIR = { 1: 0x6, 2: 0x2, 3: 0xA, 4: 0x4, 5: 0x0, 6: 0x8, 7: 0x5, 8: 0x1, 9: 0x9 };
  const BTN = { P: 0x10, K: 0x20, S: 0x40, H: 0x80, D: 0x100 };
  const CTX = { hit: 'hit', block: 'block', blocked: 'block', whiff: 'whiff', whiffed: 'whiff' };
  const KEYWORDS = ['>', 'xx', 'dl', 'dash', '66', 'jc', 'dc', 'RC', '(hit)', '(block)', '(whiff)'];

  // a step's inputs as frames (the last holds the press) and the measured-data key for it
  function recipe(input) {
    if (input === 'c.S' || input === 'f.S') return { frames: [BTN.S], key: input };
    if (input === 'dash') return { frames: [0x400], key: 'dash' };
    if (input === '66') return { frames: [DIR[6], 0, DIR[6]], key: 'dash' };
    if (input === 'RC') return { frames: [0x800], key: 'RC' };
    if (/^[789]$/.test(input)) return { frames: [DIR[Number(input)]], key: 'jump' };
    // throws as players input them (Eddienput "[6] D ]6["): the direction, then the direction + D on the next frame
    if (input === '6D' || input === '6D or 4D') return { frames: [DIR[6], DIR[6] | BTN.D], key: '6D or 4D' };
    if (input === '4D') return { frames: [DIR[4], DIR[4] | BTN.D], key: '4D', fallback: '6D or 4D' };
    let m = /^([1-9])?([PKSHD])$/.exec(input);
    if (m) return { frames: [DIR[Number(m[1] || 5)] | BTN[m[2]]], key: input };
    m = /^([1-9]{2,})([PKSHD])$/.exec(input);
    if (m) {
      const ds = [...m[1]].map(Number);
      return { frames: [...ds.slice(0, -1).map((x) => DIR[x]), DIR[ds[ds.length - 1]] | BTN[m[2]]], key: input };
    }
    m = /^(.+)~([PKSHD])$/.exec(input);
    if (m) return { frames: [BTN[m[2]]], key: input, followup: true, base: m[1] };
    return null;
  }

  const say = (input) => ({ 8: 'jump (jc)', 7: 'back jump', 9: 'forward jump', dash: 'dash' }[input] || input);

  // split into tokens: moves (with an optional (hit) / (block) / (whiff)), > , xx, dlN, ~X
  function tokenize(text) {
    const out = [];
    const re = /\s*(>|,|xx|dl\s*\d+|delay\s+\d+|~[PKSHD]|\([a-z]+\)|[^\s>,()~]+(?:~[PKSHD])?)/gy;
    let m;
    let pos = 0;
    while (pos < text.length) {
      re.lastIndex = pos;
      m = re.exec(text);
      if (!m) {
        if (/^\s*$/.test(text.slice(pos))) break;
        return { error: `can't read "${text.slice(pos).trim()}"` };
      }
      if (m[0].trim()) out.push(m[1]);
      pos = re.lastIndex;
    }
    return { tokens: out };
  }

  /*
    Work out where every step goes. opts:
      start          the frame index the first input goes on (the selected frame)
      ctx            the default: hit / block / whiff
      moves          the character's move inputs (for checking names), e.g. ["5P", "236S", ...]
      measured(key, ctx) -> the move's data in that case ({valid, hand, raw: {actionable, contact}, cancels}) or null;
                     hand: the cancels are the move file's; valid: there's frame data (needed for links)
      inputOf(key)   -> the move file's input for the move as frames, or null (optional)
      kindOf(input)  -> "normal" / "special" / "super" / ... (for special / super cancels)
    Returns {steps: [{input, frames, press, ctx, how}], end} or {error}.
  */
  function plan(text, opts) {
    const t = tokenize(text);
    if (t.error) return { error: t.error };
    const steps = [];
    let conn = null, delay = 0, cursor = opts.start;
    const moves = new Set(opts.moves || []);
    const fail = (msg) => ({ error: msg, steps });
    const canonical = (tok) => {
      if (tok === 'jc') return { input: '8', forced: 'xx' };
      if (tok === 'dc') return { input: 'dash', forced: 'xx' };
      if (/^[1-9]?[PKSHD]$/.test(tok) && !/^[1-9]/.test(tok) && tok !== 'S' && moves.has(`5${tok}`)) return { input: `5${tok}` };
      if (tok === 'S' || tok === '5S') return { error: 'S is c.S or f.S: write which (the game picks by distance)' };
      return { input: tok };
    };
    for (let i = 0; i < t.tokens.length; ++i) {
      const tok = t.tokens[i];
      if (tok === '>' || tok === ',') { if (!steps.length) return fail(`"${tok}" needs a move before it`); conn = '>'; continue; }
      if (tok === 'xx') { if (!steps.length) return fail('"xx" needs a move before it'); conn = 'xx'; continue; }
      const dl = /^(?:dl\s*|delay\s+)(\d+)$/.exec(tok);
      if (dl) {
        if (!steps.length && conn == null) cursor += Number(dl[1]); // before the first move: just wait
        else delay += Number(dl[1]);
        continue;
      }
      const c = /^\(([a-z]+)\)$/.exec(tok);
      if (c) {
        if (!CTX[c[1]]) return fail(`(${c[1]}): use (hit), (block) or (whiff)`);
        if (!steps.length) return fail(`(${c[1]}) goes after a move`);
        steps[steps.length - 1].ctx = CTX[c[1]];
        continue;
      }
      let name = tok;
      if (/^~[PKSHD]$/.test(tok)) {
        if (!steps.length) return fail(`${tok} goes after a special`);
        name = `${steps[steps.length - 1].input}${tok}`;
        conn = conn || 'xx';
      }
      const cn = canonical(name);
      if (cn.error) return fail(cn.error);
      const input = cn.input;
      const r = recipe(input) || (opts.inputOf && opts.inputOf(input) ? { key: input } : null);
      const own = r && opts.inputOf ? opts.inputOf(r.key) || opts.inputOf(input) : null;
      if (own && own.length) r.frames = own;
      if (!r || !r.frames) return fail(`"${tok}" isn't a move this can write (air moves and held or charged inputs aren't supported yet)`);
      const known = moves.has(input) || moves.has(r.key) || (r.fallback && moves.has(r.fallback)) || ['dash', '66', 'RC', '7', '8', '9'].includes(input) || r.followup || !!own;
      if (!known) return fail(`"${tok}" isn't one of this character's moves`);
      if (cn.forced) conn = cn.forced;
      const L = r.frames.length;
      let press, how;
      if (!steps.length) {
        press = cursor + delay + L - 1;
        how = 'start';
      } else {
        const prev = steps[steps.length - 1];
        const m = opts.measured(prev.key, prev.ctx) || (prev.fallback ? opts.measured(prev.fallback, prev.ctx) : null);
        if (!m || !(m.valid || m.hand)) {
          if (!delay) return fail(`${prev.input}${m ? ` (${prev.ctx}: ${m.note || 'not measured'})` : ' isn\'t measured'}: add dlN before ${input} (frames after ${prev.input}'s press)`);
          press = prev.press + delay;
          how = `${delay}f after ${prev.input}`;
        } else {
          const kind = opts.kindOf ? opts.kindOf(input) : '';
          // the window in this move's context, else in any other (hit, block and whiff aren't told apart for cancels)
          const w = windowOf(m, r.key, input, kind) || CONTEXTS.map((c) => opts.measured(prev.key, c))
            .map((x) => (x && (x.valid || x.hand) ? windowOf(x, r.key, input, kind) : null)).find(Boolean);
          let start;
          if (r.key === 'RC' && (conn || '>') === 'xx') {
            // RC isn't measured (it cancels almost anything): on the frame the move connects, else its first active frame
            const raw = m.raw || {};
            const at = raw.contact || ((raw.active || [])[0] || [])[0];
            if (!at) return fail(`${prev.input} has no contact or active frame to RC on: use > dlN RC`);
            start = at + delay;
            how = `RC on ${prev.input}'s frame ${start}`;
          } else if ((conn || '>') === 'xx') {
            if (!w && kind === 'super' && !m.hand) return fail(`super cancels aren't measured (checked by hand): write ${prev.input} > dlN ${input}`);
            if (!w) return fail(`${say(input)} can't cancel ${prev.input} (${m.hand ? 'not in the move file' : 'measured'})`);
            start = w.first + delay;
            if (start > w.last) return fail(`dl${delay} is too late: ${input} can only cancel ${prev.input} until its frame ${w.last}`);
            how = `cancel on ${prev.input}'s frame ${start}${w.draft ? ' (draft)' : ''}`;
          } else if (w && kind === 'normal') {
            start = w.first + delay;
            how = `gatling on ${prev.input}'s frame ${start}${w.draft ? ' (draft)' : ''}`;
          } else if (m.valid && m.raw && m.raw.actionable) {
            start = m.raw.actionable + delay;
            how = `link on ${prev.input}'s frame ${start}`;
          } else {
            if (!delay) return fail(`${prev.input} has no frame data to time a link (${prev.ctx}): add dlN before ${input} (frames after ${prev.input}'s press)`);
            start = delay + 1;
            how = `${delay}f after ${prev.input}`;
          }
          press = prev.press + start - 1;
        }
        if (press - L + 1 <= prev.press) press = prev.press + L; // its inputs come after the press before it
      }
      steps.push({ input, key: r.key, fallback: r.fallback, frames: r.frames, press, ctx: opts.ctx, how });
      conn = null;
      delay = 0;
    }
    if (conn) return fail(`"${conn}" needs a move after it`);
    if (delay && steps.length) return fail(`dl${delay} needs a move after it`);
    return { steps, end: steps.length ? steps[steps.length - 1].press : cursor };
  }

  // write the steps into frames (overwriting); each button is a tap, released on the next frame
  function write(frames, steps) {
    for (const s of steps) {
      const first = s.press - s.frames.length + 1;
      while (frames.length <= s.press + 1) frames.push(0);
      s.frames.forEach((x, i) => { frames[first + i] = x; });
      frames[s.press + 1] &= ~0x9f0; // buttons and RC released
    }
    return frames;
  }

  // the cancel window B has out of a move's data m (by name, or by class: special / super cancels, jump, dash)
  const CONTEXTS = ['hit', 'block', 'whiff'];
  function windowOf(m, key, input, kind) {
    const cancels = (m && m.cancels) || {};
    return cancels[key] || cancels[input] || ((key === 'c.S' || key === 'f.S') ? cancels['5S'] : null) ||
      ((kind === 'special' || kind === 'other') ? cancels.special : null) || (kind === 'super' ? cancels.super : null) ||
      (key === 'jump' || key === '8' ? cancels.jump : null) || (key === 'dash' ? cancels.dash : null);
  }

  // Checking a timeline: the moves in it, and any pressed where they can't come out. A move pressed while the move
  // before it is still busy must be one of its cancels, inside the window. Hit, block and whiff aren't told apart: a
  // press inside the window for any of them is fine, and a move counts as busy until the earliest it can act in any.
  // opts: {measured(key, ctx), kindOf(input), identify(frames, i, prev) -> the move keys a new button press at frame i
  // could be (["c.S", "f.S"] when it depends on distance; prev: the move found before it, for follow-ups such as
  // 214S~S)}. Returns {moves: [{input, press}], problems: [{press, input, prev, message, earliest}]}. Where there's no
  // frame data for the move before, nothing is said (it can't be told).
  function check(frames, opts) {
    const found = [];
    for (let i = 0; i < frames.length; ++i) {
      const now = frames[i] & 0x9f0, before = i > 0 ? frames[i - 1] & 0x9f0 : 0;
      if (!(now & ~before)) continue;
      if ((now & ~before) === 0x800) { found.push({ input: 'RC', keys: ['RC'], press: i }); continue; }
      const keys = opts.identify(frames, i, found[found.length - 1] || null) || [];
      if (keys.length) found.push({ input: keys[0], keys, press: i });
    }
    const problems = [];
    // each press is checked against the last move that could come out (a press that can't doesn't come out in game)
    let prev = found[0];
    for (let k = 1; k < found.length; ++k) {
      const cur = found[k];
      const ok = () => { prev = cur; };
      if (cur.input === 'RC') { ok(); continue; } // RC cancels almost anything
      const datas = CONTEXTS.map((c) => prev.keys.map((x) => opts.measured(x, c)).find((x) => x && (x.valid || x.hand))).filter(Boolean);
      const acts = datas.filter((m) => m.valid && m.raw && m.raw.actionable).map((m) => m.raw.actionable);
      if (!acts.length) { ok(); continue; }
      const actionable = Math.min(...acts);
      const at = cur.press - prev.press + 1; // prev's frame cur is pressed on (prev's press = 1)
      if (at >= actionable) { ok(); continue; } // prev has recovered: anything goes
      const windows = datas.flatMap((m) => cur.keys.map((x) => windowOf(m, x, x, opts.kindOf ? opts.kindOf(x) : ''))).filter(Boolean);
      if (windows.some((w) => at >= w.first && at <= w.last)) { ok(); continue; }
      const name = cur.keys.join(' / ');
      const first = windows.length ? Math.min(...windows.map((w) => w.first)) : 0;
      const last = windows.length ? Math.max(...windows.map((w) => w.last)) : 0;
      const message = windows.length
        ? `${name} on frame ${cur.press}: ${at < first ? 'too early' : 'too late'} to cancel ${prev.input} (it can cancel on ${prev.input}'s frames ${first}-${last}; this is its frame ${at})`
        : `${name} on frame ${cur.press}: ${prev.input} is still busy (its frame ${at}; it can act again on its frame ${actionable}) and ${name} isn't one of its cancels`;
      problems.push({ press: cur.press, input: name, prev: prev.input, message,
        earliest: prev.press + (windows.length && at < first ? first : actionable) - 1 });
    }
    return { moves: found.map(({ input, press }) => ({ input, press })), problems };
  }

  // Tab: complete the token being typed from the move list and the keywords
  function complete(text, moves) {
    const m = /(\S*)$/.exec(text);
    const part = m[1];
    if (!part) return [];
    const pool = [...new Set([...moves.filter((x) => !/\s/.test(x) || x === '6D or 4D'), '6D', '4D', ...KEYWORDS])];
    // shortest first, then in button order (P K S H D), as move lists read
    const rank = (x) => x.split('').map((ch) => ('PKSHD'.indexOf(ch) + 1 || 0) + (/[0-9]/.test(ch) ? Number(ch) * 10 : 0));
    const cmp = (a, b) => {
      if (a.length !== b.length) return a.length - b.length;
      const ra = rank(a), rb = rank(b);
      for (let i = 0; i < ra.length; ++i) if (ra[i] !== rb[i]) return ra[i] - rb[i];
      return a.localeCompare(b);
    };
    return pool.filter((x) => x.toLowerCase().startsWith(part.toLowerCase()) && x !== part).sort(cmp);
  }

  return { plan, write, check, windowOf, complete, recipe, tokenize };
})();

if (typeof module !== 'undefined' && module.exports) module.exports = combo;
