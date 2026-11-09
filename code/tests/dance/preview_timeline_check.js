// Standalone check (node) of the format 2 viewer logic: extracts timelineAt() from docs/dance/preview/index.html
// and validates code/tests/dance/fixtures/preview/format2-sample.json. Run: node code/tests/dance/preview_timeline_check.js
const fs = require('fs'), path = require('path'), assert = require('assert');
const root = path.resolve(__dirname, '..', '..', '..');
const html = fs.readFileSync(path.join(root, 'docs/dance/preview/index.html'), 'utf8');
const m = html.match(/\/\/ BEGIN timelineAt\r?\n([\s\S]*?)\/\/ END timelineAt/);
assert(m, 'timelineAt not found');
const timelineAt = new Function(m[1] + '; return timelineAt;')();
const mb = html.match(/\/\/ BEGIN beatHelpers\r?\n([\s\S]*?)\/\/ END beatHelpers/);
assert(mb, 'beatHelpers not found');
const { beatsOf, lastAtOrBefore, drumEvents } = new Function(mb[1] + '; return { beatsOf, lastAtOrBefore, drumEvents };')();
const mf = html.match(/\/\/ BEGIN engineFiles\r?\n([\s\S]*?)\/\/ END engineFiles/);
assert(mf, 'engineFiles not found');
const engineFilesOf = new Function(mf[1] + '; return engineFilesOf;')();
assert.deepStrictEqual(engineFilesOf({ files: ['preview-engine-0.json', 'preview-engine-1.json'] }), ['preview-engine-0.json', 'preview-engine-1.json']);
assert.strictEqual(engineFilesOf(null), null);
assert.strictEqual(engineFilesOf({}), null);
assert.strictEqual(engineFilesOf({ files: 'x' }), null);
assert.strictEqual(engineFilesOf({ files: [] }), null);
assert.deepStrictEqual(engineFilesOf({ files: ['a.json', 3, ''] }), ['a.json']);
const d = JSON.parse(fs.readFileSync(path.join(root, 'code/tests/dance/fixtures/preview/format2-sample.json'), 'utf8'));
assert.strictEqual(d.format, 2);
for (const c of d.clips) {
  assert.strictEqual(c.rot.length, c.frames * c.joints.length * 4);
  assert.strictEqual(c.hips.length, c.frames * 3);
  if (c.kind === 'engine') {
    assert.strictEqual(c.timeline[0].frame, 0);
    for (let i = 1; i < c.timeline.length; i++) assert(c.timeline[i].frame > c.timeline[i - 1].frame);
  }
}
const eng = d.clips.find(c => c.kind === 'engine'), tl = eng.timeline;
assert.strictEqual(timelineAt(null, 3), null);
assert.strictEqual(timelineAt([], 3), null);
assert.strictEqual(timelineAt(tl, 0).state, 'Silence');
assert.strictEqual(timelineAt(tl, 1).state, 'Silence');
assert.strictEqual(timelineAt(tl, 2).state, 'Warm-up');
assert.strictEqual(timelineAt(tl, 3).fading, true);
assert.strictEqual(timelineAt(tl, 4).state, 'Peak');
assert.strictEqual(timelineAt(tl, 5).phrase, 'house.groove-two');
assert.strictEqual(timelineAt(tl, 999).state, 'Peak');
assert.strictEqual(timelineAt(tl, -1).state, 'Silence');
// beat helpers
const near = (a, b) => Math.abs(a - b) < 1e-9;
assert.deepStrictEqual(beatsOf({ beats: [0.1, 0.6], bpm: 120, counts: 8 }), [0.1, 0.6]);
const pb = beatsOf({ bpm: 120, counts: 4 });
assert.strictEqual(pb.length, 4);
assert(near(pb[3], 1.5));
assert.strictEqual(lastAtOrBefore([], 1), -1);
assert.strictEqual(lastAtOrBefore([0.5, 1, 2], 0.2), -1);
assert.strictEqual(lastAtOrBefore([0.5, 1, 2], 0.5), 0);
assert.strictEqual(lastAtOrBefore([0.5, 1, 2], 1.99), 1);
assert.strictEqual(lastAtOrBefore([0.5, 1, 2], 99), 2);
const de = drumEvents([0, 0.5, 1, 1.5, 2], 2.5);
assert.deepStrictEqual(de.kind, ['k', 'h', 'kc', 'h', 'k', 'h', 'kc', 'h', 'k', 'h']);
assert(near(de.t[1], 0.25) && near(de.t[9], 2.25));
for (let i = 1; i < de.t.length; i++) assert(de.t[i] > de.t[i - 1]);
// engine beats: a silent gap produces no off-beat that is longer than a second
const gap = drumEvents([0, 0.5, 4.5], 5);
assert.deepStrictEqual(gap.kind, ['k', 'h', 'kc', 'k']);
console.log('preview_timeline_check: OK');
