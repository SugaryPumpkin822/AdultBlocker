'use strict';
const test = require('node:test');
const assert = require('node:assert');
const { hostnameFromUrl, buildMessage } = require('../validation.js');

test('only web hostnames are accepted', () => {
  assert.equal(hostnameFromUrl('https://WWW.Example.com./path?q=secret'), 'www.example.com');
  for (const bad of ['chrome://settings', 'file:///c:/x', 'http://127.0.0.1/', 'http://[::1]/', 'http://localhost/', 'nonsense'])
    assert.equal(hostnameFromUrl(bad), null, bad);
});

test('messages are validated and stripped', () => {
  const m = buildMessage({ type: 'report', id: '1', domain: 'a.test', category: 'other', extra: 'x' });
  assert.deepEqual(m, { type: 'report', id: '1', domain: 'a.test', category: 'other', comment: '' });
  assert.throws(() => buildMessage({ type: 'report', id: '1', domain: 'a.test/x', category: 'other' }));
  assert.throws(() => buildMessage({ type: 'report', id: '1', domain: 'a.test', category: 'nope' }));
  assert.throws(() => buildMessage({ type: 'delete', id: '1', domain: 'a.test' }));
});
