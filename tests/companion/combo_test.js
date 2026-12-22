// Combo console parser (tools/companion/static/combo.js): links, gatlings, cancels, (hit)/(block)/(whiff), dl, errors, Tab completion.
// Run: node tests/companion/combo_test.js
const combo=require('../../tools/companion/static/combo.js');
const assert=require('assert');
// measured data: 5P startup 5, actionable 22 on hit; cancels: 2K 11-14 on hit, special 5-17 on hit/block
const md={ '5P': {hit:{valid:true,raw:{actionable:22,contact:5},cancels:{'2K':{first:11,last:14},special:{first:5,last:17}}},
                  block:{valid:true,raw:{actionable:22,contact:5},cancels:{special:{first:5,last:17}}},
                  whiff:{valid:true,raw:{actionable:16,contact:0,active:[[5,7]]},cancels:{}}},
           '2K': {hit:{valid:true,raw:{actionable:24},cancels:{special:{first:6,last:18}}},block:{valid:true,raw:{actionable:24},cancels:{}}}};
const opts=(ctx)=>({start:30, ctx, moves:['5P','2K','236S','236P','c.S','f.S','6D or 4D','632146H'], measured:(k,c)=>md[k]?md[k][c]:null,
  kindOf:(i)=>/^\d{3,}/.test(i)?(i.length>5?'super':'special'):'normal'});
let r=combo.plan('5P > 2K xx 236S', opts('hit'));
assert(!r.error, r.error); console.log(r.steps.map(s=>`${s.input}@${s.press} ${s.how}`).join(' | '));
assert.deepStrictEqual(r.steps.map(s=>s.press),[30, 40, 45]);
r=combo.plan('5P > 2K', opts('block')); assert(r.steps[1].press===30+11-1, JSON.stringify(r.steps)); // a window in any context counts: hit's gatling
r=combo.plan('5P(hit) > 2K(block) xx 236S', opts('block')); console.log(r.error);
r=combo.plan('5P xx 236S', opts('whiff')); assert(!r.error && r.steps[1].press===30+5-1, JSON.stringify(r)); // hit's window
r=combo.plan('2K xx 5P', opts('hit')); assert(r.error && r.error.includes("can't cancel"), r.error);
r=combo.plan('dl5 5P > dl3 2K', opts('hit')); assert(r.steps[0].press===35 && r.steps[1].press===35+11+3-1, JSON.stringify(r.steps));
r=combo.plan('5P xx dl20 236S', opts('hit')); console.log(r.error); assert(r.error.includes('too late'));
r=combo.plan('632146H > 5P', opts('hit')); console.log(r.error); assert(r.error.includes('add dl'));
r=combo.plan('632146H > dl40 5P', opts('hit')); assert(!r.error && r.steps[1].press===30+5+40);
r=combo.plan('5P > S', opts('hit')); console.log(r.error);
r=combo.plan('P', opts('hit')); assert(r.steps[0].input==='5P');
r=combo.plan('5P xx jc', opts('hit')); console.log(r.error);
console.log(combo.complete('5P > 23', ['5P','236S','236P','2K','236236K']));
const f=combo.write(new Array(30).fill(0), combo.plan('5P > 2K xx 236S', opts('hit')).steps); console.log(f.slice(28).map(x=>x.toString(16)).join(','));
r=combo.plan('5P xx RC', opts('hit')); assert(!r.error && r.steps[1].press===30+5-1, JSON.stringify(r));
r=combo.plan('5P xx dl2 RC', opts('whiff')); assert(!r.error, r.error);
r=combo.plan('6D', opts('hit')); assert(!r.error && r.steps[0].frames.length===2 && r.steps[0].press===31, JSON.stringify(r));
r=combo.plan('4D', opts('hit')); assert(!r.error && r.steps[0].frames[1]===(0x4|0x100), JSON.stringify(r));
// the move file's cancels (hand: true): drafts say so; no frame data means a link needs dl; its input is what's written
const hd={ '5K': {hit:{valid:false,hand:true,cancels:{'2D':{first:9,last:14,draft:true},'236K':{first:7,last:20}}},block:{valid:false,hand:true,cancels:{}}} };
const hopts=(ctx)=>({start:0, ctx, moves:['5K','2D','236K','6D or 4D'], measured:(k,c)=>hd[k]?hd[k][c]:null,
  kindOf:(i)=>/^\d{3,}/.test(i)?'special':'normal', inputOf:(k)=>({'5K':[0x20],'6D or 4D':[0x8,0x8,0x108]})[k]||null});
r=combo.plan('5K xx 236K', hopts('hit')); assert(!r.error && r.steps[1].press===6, JSON.stringify(r)); assert(!/draft/.test(r.steps[1].how), r.steps[1].how);
r=combo.plan('5K > 2D', hopts('hit')); assert(!r.error && /draft/.test(r.steps[1].how), JSON.stringify(r));
r=combo.plan('5K xx 2D', hopts('block')); assert(!r.error, r.error); // listed on hit: fine on block too (contexts aren't told apart)
r=combo.plan('5K xx 6D', hopts('hit')); assert(r.error && r.error.includes('not in the move file'), r.error);
r=combo.plan('5K > 6D', hopts('block')); assert(r.error && r.error.includes('add dlN'), r.error);
r=combo.plan('5K > dl20 6D', hopts('block')); assert(!r.error && r.steps[1].press===20 && r.steps[1].frames.length===3, JSON.stringify(r));
// checking a timeline: a press while the move before is busy must be a listed cancel, inside its window
{
  const md2 = { '5P': { hit: { valid: true, hand: true, raw: { actionable: 18 }, cancels: { '2K': { first: 8, last: 12 }, special: { first: 6, last: 14 } } } },
                '2K': { hit: { valid: true, hand: true, raw: { actionable: 20 }, cancels: {} } } };
  const ids = { 0x10: ['5P'], 0x20: ['2K'], 0x40: ['c.S', 'f.S'] };
  const copts = { ctx: 'hit', measured: (k, c) => md2[k] ? md2[k][c] : null, kindOf: (i) => (/^\d{3}/.test(i) ? 'special' : 'normal'),
    identify: (f, i) => { if (f[i] & 0x40 && i >= 2 && (f[i - 2] & 0xF) === 0x2) return ['236S']; return ids[f[i] & 0x1f0] || []; } };
  const tl = (presses, len = 60) => { const f = new Array(len).fill(0); for (const [at, bits] of presses) f[at] = bits; return f; };
  let c = combo.check(tl([[5, 0x10], [14, 0x20]]), copts); // 2K on 5P's frame 10: inside 8-12
  assert(c.problems.length === 0 && c.moves.length === 2, JSON.stringify(c));
  c = combo.check(tl([[5, 0x10], [9, 0x20]]), copts); // 5P's frame 5: too early
  assert(c.problems.length === 1 && /too early to cancel 5P/.test(c.problems[0].message) && c.problems[0].earliest === 12, JSON.stringify(c));
  c = combo.check(tl([[5, 0x10], [20, 0x20]]), copts); // frame 16: past the window, 5P still busy until 18
  assert(c.problems.length === 1 && /too late/.test(c.problems[0].message), JSON.stringify(c));
  c = combo.check(tl([[5, 0x10], [23, 0x20]]), copts); // frame 19: 5P recovered, a link
  assert(c.problems.length === 0, JSON.stringify(c));
  c = combo.check(tl([[5, 0x20], [10, 0x10]]), copts); // 5P out of 2K: not a cancel of 2K
  assert(c.problems.length === 1 && /isn't one of its cancels/.test(c.problems[0].message), JSON.stringify(c));
  c = combo.check(tl([[5, 0x10], [9, 0x2], [10, 0xA], [11, 0x48]]), copts); // 236S on 5P's frame 7: special cancel
  assert(c.problems.length === 0 && c.moves[1].input === '236S', JSON.stringify(c));
  c = combo.check(tl([[5, 0x10], [9, 0x800]]), copts); // RC: always
  assert(c.problems.length === 0, JSON.stringify(c));
  c = combo.check(tl([[5, 0x10], [8, 0x10], [14, 0x20]]), copts); // a 5P that can't come out: 2K is still checked against the first 5P
  assert(c.problems.length === 1 && c.problems[0].press === 8, JSON.stringify(c));
  c = combo.check(tl([[5, 0x40], [9, 0x10]]), copts); // no data for c.S: nothing said
  assert(c.problems.length === 0, JSON.stringify(c));
}
// contexts aren't told apart: a window on block only still makes it fine; busy until the earliest it can act in any
{
  const md3 = { '5P': { hit: { valid: true, raw: { actionable: 20 }, cancels: {} }, block: { valid: true, raw: { actionable: 16 }, cancels: { '2K': { first: 8, last: 12 } } } } };
  const o3 = { measured: (k, c) => md3[k] ? md3[k][c] : null, kindOf: () => 'normal', identify: (f, i) => ({ 0x10: ['5P'], 0x20: ['2K'] })[f[i] & 0x1f0] || [] };
  const tl = (presses) => { const f = new Array(40).fill(0); for (const [at, bits] of presses) f[at] = bits; return f; };
  assert(combo.check(tl([[5, 0x10], [14, 0x20]]), o3).problems.length === 0); // 5P's frame 10: block's window
  assert(combo.check(tl([[5, 0x10], [20, 0x20]]), o3).problems.length === 0); // frame 16: can act on block
  assert(combo.check(tl([[5, 0x10], [18, 0x20]]), o3).problems.length === 1); // frame 14: past the window, still busy
}
// a rekka: S during 214S is its follow-up 214S~S (identify gets the move before), checked against 214S's cancels
{
  const md4 = { '214S': { hit: { valid: true, hand: true, raw: { actionable: 50 }, cancels: { '214S~S': { first: 13, last: 43 } } } } };
  const o4 = { measured: (k, c) => md4[k] ? md4[k][c] : null, kindOf: (i) => (/^\d{3}/.test(i) ? 'special' : 'normal'),
    identify: (f, i, prev) => { const b = 'PKSHD'[[0x10, 0x20, 0x40, 0x80, 0x100].indexOf(f[i] & 0x1f0)];
      if (prev && prev.input === '214S') return [`214S~${b}`];
      return (f[i - 2] & 0xF) === 0x2 && (f[i - 1] & 0xF) === 0x6 ? [`214${b}`] : [b === 'S' ? 'c.S' : `5${b}`]; } };
  const f = new Array(60).fill(0); f[3] = 0x2; f[4] = 0x6; f[5] = 0x46;
  f[25] = 0x40; // 214S's frame 21
  let c = combo.check(f, o4);
  assert(c.problems.length === 0 && c.moves[1].input === '214S~S', JSON.stringify(c));
  f[25] = 0; f[60 - 50] = 0; f[11] = 0x40; // 214S's frame 7: too early for ~S
  c = combo.check(f, o4);
  assert(c.problems.length === 1 && /too early to cancel 214S/.test(c.problems[0].message) && c.problems[0].earliest === 17, JSON.stringify(c));
  // the console: 214S ~S and 214S xx 214S~S write S on 214S's frame 13, with the move file's input for 214S~S
  const po = { start: 0, ctx: 'hit', moves: ['214S', '214S~S'], measured: (k, c) => md4[k] ? md4[k][c] : null, kindOf: o4.kindOf,
    inputOf: (k) => ({ '214S~S': [0x40] })[k] || null };
  for (const line of ['214S ~S', '214S xx 214S~S']) {
    const r = combo.plan(line, po);
    assert(!r.error && r.steps[1].key === '214S~S' && r.steps[1].press === r.steps[0].press + 12 && r.steps[1].frames.length === 1, line + ' ' + JSON.stringify(r));
  }
}
console.log('ok');
