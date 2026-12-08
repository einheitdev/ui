// test_vectors.js: the console's scripts against the vectors their C++
// twins are tested with. Run by ctest under node:
//
//   node tests/js/test_vectors.js <tests dir> <assets dir>
//
// number_vectors.json for assets/console/numbers.js (format, exact,
// parse), widget_vectors.json for assets/console/widgets.js (what each
// typed field takes, refuses and tidies). Exits non-zero on the first
// list of failures, naming each.
'use strict';

const fs = require('fs');
const path = require('path');

const testsDir = path.resolve(process.argv[2]);
const assetsDir = path.resolve(process.argv[3]);
const numbers = require(path.join(assetsDir, 'console', 'numbers.js'));
// widgets.js finds ConsoleNumbers on the global object, as on a page.
globalThis.ConsoleNumbers = numbers;
const widgets = require(path.join(assetsDir, 'console', 'widgets.js'));

const DEFAULT = { style: 'grouped', group: ',', bytes: 'binary' };
const failed = [];
let checked = 0;

function expect(what, got, want) {
  checked += 1;
  if (got !== want) {
    failed.push(`${what}: got ${JSON.stringify(got)}, ` +
                `want ${JSON.stringify(want)}`);
  }
}

const nv = JSON.parse(
    fs.readFileSync(path.join(testsDir, 'number_vectors.json'), 'utf8'));
for (const v of nv.format) {
  const f = Object.assign({}, DEFAULT, v.fmt || {});
  const tag = `format ${v.kind} ${JSON.stringify(v.value)} ` +
              JSON.stringify(v.fmt || {});
  expect(tag, numbers.format(v.value, v.kind, f), v.out);
  if (v.exact !== undefined) {
    expect('exact ' + tag, numbers.exact(v.value, v.kind, f), v.exact);
  }
}
for (const v of nv.parse) {
  const f = Object.assign({}, DEFAULT, v.fmt || {});
  expect(`parse ${v.units} ${JSON.stringify(v.typed)} ` +
         JSON.stringify(v.fmt || {}),
         numbers.parse(v.typed, v.units, f), v.out);
}

const wv = JSON.parse(
    fs.readFileSync(path.join(testsDir, 'widget_vectors.json'), 'utf8'));
for (const v of wv) {
  const opts = Object.assign({}, v.opts || {});
  const tag = `widget ${v.type} ${JSON.stringify(v.value)} ` +
              JSON.stringify(v.opts || {});
  const why = widgets.validate(v.type, v.value, opts);
  expect(tag + ' taken', why === '', v.ok);
  if (v.why !== undefined) expect(tag + ' refusal', why, v.why);
  if (v.tidy !== undefined) {
    expect(tag + ' tidy', widgets.tidy(v.type, v.value, opts), v.tidy);
  }
}

if (failed.length) {
  console.log(failed.join('\n'));
  console.log(`${failed.length} of ${checked} checks failed`);
  process.exit(1);
}
console.log(`${checked} checks passed`);
