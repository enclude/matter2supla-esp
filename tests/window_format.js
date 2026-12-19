// SPDX-License-Identifier: GPL-2.0-or-later
const assert = require('node:assert/strict');
const { windowText } = require('../webflasher/site/file.js');

for (const [from, to, expected] of [
  [0, 0, 'cała doba, pn'],
  [480, 480, '24 godziny od 8:00, pn'],
  [1320, 360, '22:00-6:00, pn'],
]) {
  assert.equal(windowText({ valid: true, from, to, days: 1 }), expected);
}
