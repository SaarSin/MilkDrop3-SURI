// Standalone check (node) of the format 2 viewer logic: extracts timelineAt() from docs/dance/preview/index.html
// and validates code/tests/dance/fixtures/preview/format2-sample.json. Run: node code/tests/dance/preview_timeline_check.js
const fs = require('fs'), path = require('path'), assert = require('assert');
const root = path.resolve(__dirname, '..', '..', '..');
const html = fs.readFileSync(path.join(root, 'docs/dance/preview/index.html'), 'utf8');
const m = html.match(/\/\/ BEGIN timelineAt\r?\n([\s\S]*?)\/\/ END timelineAt/);
assert(m, 'timelineAt not found');
const timelineAt = new Function(m[1] + '; return timelineAt;')();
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
console.log('preview_timeline_check: OK');
