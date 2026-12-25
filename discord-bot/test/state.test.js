import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { readState, writeState } from '../src/state.js';

function tempFile(t) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'frisquila-'));
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
  return path.join(dir, 'state.json');
}

test('estado: grava, relê e não deixa temporário', t => {
  const file = tempFile(t);
  assert.deepEqual(readState(file).users, {});
  writeState(file, { ...readState(file), users: { 1: { links: true } } });
  assert.deepEqual(readState(file).users, { 1: { links: true } });
  assert.deepEqual(fs.readdirSync(path.dirname(file)), ['state.json']);
});

test('estado ilegível fica guardado em vez de ser sobrescrito', t => {
  const file = tempFile(t);
  fs.writeFileSync(file, '{"users":{"1":');
  const state = readState(file);
  assert.deepEqual(state.guilds, {});
  writeState(file, state);
  const aside = fs.readdirSync(path.dirname(file)).find(f => f.includes('ilegivel'));
  assert.equal(fs.readFileSync(path.join(path.dirname(file), aside), 'utf8'), '{"users":{"1":');
});
