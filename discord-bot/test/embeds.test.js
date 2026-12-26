import assert from 'node:assert/strict';
import test from 'node:test';
import { CANARIES, EMBED_SERVICES, EmbedHealth, EmbedPicker } from '../src/embeds.js';

const html = body => () => new Response(body, { headers: { 'content-type': 'text/html; charset=utf-8' } });
const file = (type, size) => () => new Response(new Uint8Array(size), { headers: { 'content-type': type } });
const page = (property, url) => html(`<meta property="${property}" content="${url}"/>`);
const down = () => new Response('erro', { status: 504, headers: { 'content-type': 'text/html' } });
const service = name => ({ name, url: path => `https://${name}/${path}` });

/** Picker com serviços a.test, b.test… e respostas por começo de endereço. */
function setup(routes, options = {}) {
  const calls = [];
  const names = [...new Set(Object.keys(routes).map(r => new URL(r).hostname))].filter(h => h.endsWith('.test'));
  const list = names.map(service);
  const picker = new EmbedPicker({
    services: { x: list, tiktok: list, instagram: list }, hedgeMs: 1000, ...options,
    fetch: async (url, { signal }) => {
      calls.push(url);
      const route = Object.keys(routes).filter(r => url.startsWith(r)).sort((a, b) => b.length - a.length)[0];
      return route ? routes[route](signal) : down();
    },
  });
  return { picker, calls };
}

test('cada rede tem pelo menos 5 serviços e posts de referência', () => {
  for (const network of ['x', 'tiktok', 'instagram']) {
    const names = EMBED_SERVICES[network].map(s => s.name);
    assert.ok(names.length >= 5, network);
    assert.equal(new Set(names).size, names.length);
    assert.ok(CANARIES[network].length >= 2);
    for (const s of EMBED_SERVICES[network]) assert.match(s.url('p/abc/'), /^https:\/\/[\w.-]+\//);
  }
});

test('serviço fora do ar ou com vídeo vazio: usa o próximo, e o que falhou vai para o fim da fila', async () => {
  const { picker, calls } = setup({
    'https://a.test/': down,
    'https://b.test/': page('og:video', 'https://cdn.example/vazio.mp4'),
    'https://cdn.example/vazio.mp4': file('video/mp4', 20),
    'https://c.test/': page('og:video', 'https://cdn.example/v.mp4?a=1&amp;b=2'),
    'https://cdn.example/v.mp4?a=1&b=2': file('video/mp4', 9000),
  });
  assert.equal(await picker.link('tiktok', '@u/video/1'), 'https://c.test/@u/video/1');
  const before = calls.length;
  await picker.link('tiktok', '@u/video/1');
  assert.equal(calls.length, before, 'acerto fica em cache');
  await picker.link('tiktok', '@u/video/2');
  assert.equal(calls[before], 'https://c.test/@u/video/2');
});

test('formatos: mídia direta, prévia do Mastodon, API própria e página do site original', async () => {
  const signal = new AbortController().signal;
  const { picker } = setup({
    'https://direto.test/': file('video/mp4', 9000),
    'https://masto.test/': html("<link href='https://masto.test/users/u/statuses/77' rel='alternate' type='application/activity+json'>"),
    'https://masto.test/api/v1/statuses/77': () => Response.json({ media_attachments: [{ type: 'image', url: 'https://cdn.example/f.jpg' }, { type: 'video', url: 'https://cdn.example/v.mp4' }] }),
    'https://cdn.example/v.mp4': file('video/mp4', 9000),
    'https://cdn.example/f.jpg': file('image/jpeg', 9000),
    'https://api.example/': () => Response.json({ mediaURLs: ['https://cdn.example/f.jpg', 'https://cdn.example/v.mp4'] }),
    'https://capa.test/': page('og:video', 'https://cdn.example/f.jpg'),
    'https://www.tiktok.com/': page('og:image', 'https://cdn.example/f.jpg'),
    'https://interno.test/': page('og:video', 'https://127.0.0.1/v.mp4'),
  });
  assert.equal(await picker.delivers(service('direto.test'), 'p', signal), 'video');
  assert.equal(await picker.delivers(service('masto.test'), 'p', signal), 'video');
  assert.equal(await picker.delivers({ ...service('api.test'), check: () => 'https://api.example/p' }, 'p', signal), 'video');
  assert.equal(await picker.delivers(service('capa.test'), 'p', signal), 'image', 'foto em og:video é foto');
  assert.equal(await picker.delivers(service('www.tiktok.com'), 'p', signal), null, 'mandou para o site original');
  assert.equal(await picker.delivers(service('interno.test'), 'p', signal), null, 'endereço que não é público');
});

test('só foto precisa de dois serviços concordando; em reel não serve', async () => {
  const photo = page('og:image', 'https://cdn.example/f.jpg');
  const routes = {
    'https://a.test/': photo, 'https://b.test/': page('og:video', 'https://cdn.example/v.mp4'), 'https://c.test/': photo,
    'https://cdn.example/f.jpg': file('image/jpeg', 9000), 'https://cdn.example/v.mp4': file('video/mp4', 9000),
  };
  assert.equal(await setup(routes).picker.link('instagram', 'p/1/'), 'https://b.test/p/1/', 'o primeiro só mostrava a capa');
  const photos = { ...routes, 'https://b.test/': photo };
  assert.equal(await setup(photos).picker.link('instagram', 'p/1/'), 'https://a.test/p/1/');
  assert.equal(await setup(photos).picker.link('instagram', 'reel/1/'), null);
});

test('serviço lento não segura a resposta, e o preferido vai primeiro', async () => {
  const never = signal => new Promise((_, reject) => signal.addEventListener('abort', () => reject(signal.reason)));
  const video = file('video/mp4', 9000);
  const { picker, calls } = setup({ 'https://a.test/': never, 'https://b.test/': video, 'https://c.test/': video }, { hedgeMs: 20 });
  assert.equal(await picker.link('x', 'u/status/1'), 'https://b.test/u/status/1');
  assert.equal(await picker.link('x', 'u/status/2', 'c.test'), 'https://c.test/u/status/2');
  assert.equal(calls.at(-1), 'https://c.test/u/status/2');
  assert.ok(picker.failing.has('a.test'), 'o lento vai para o fim da fila');
  const stuck = setup({ 'https://a.test/': never }, { hedgeMs: 5, limitMs: 40 });
  assert.equal(await stuck.picker.link('x', 'u/status/1'), null, 'limite total');
});

test('EmbedHealth avisa uma vez quando todos caem e uma quando volta', async () => {
  let working = false, sends = true;
  const alerts = [], saved = {};
  let saves = 0;
  const health = new EmbedHealth({
    picker: { find: async () => (working ? {} : null) }, down: saved, wait: async () => {}, save: () => saves++,
    notify: async (network, isDown) => { alerts.push(`${network}:${isDown}`); return sends; },
    canaries: { tiktok: ['a', 'b'] },
  });
  sends = false;
  await health.check('tiktok');
  assert.equal(saved.tiktok, undefined, 'aviso que não saiu é tentado de novo');
  sends = true;
  await Promise.all([health.check('tiktok'), health.check('tiktok')]);
  await health.checkAll();
  assert.deepEqual(alerts, ['tiktok:true', 'tiktok:true']);
  assert.ok(saved.tiktok);
  working = true;
  await health.checkAll();
  await health.checkAll();
  assert.deepEqual(alerts.slice(2), ['tiktok:false']);
  assert.equal(saved.tiktok, undefined);
  assert.equal(saves, 2);
});

test('EmbedHealth não avisa em queda passageira nem quando só um post sumiu', async () => {
  const alerts = [];
  let calls = 0;
  const make = find => new EmbedHealth({ picker: { find }, wait: async () => {}, canaries: { x: ['a', 'b'] }, notify: async () => alerts.push(1) });
  await make(async () => (++calls > 2 ? {} : null)).check('x');
  await make(async (network, path) => (path === 'b' ? {} : null)).check('x');
  assert.deepEqual(alerts, []);
  // Vários links falhando seguidos: uma conferência só.
  let finds = 0;
  const health = make(async () => (finds++, {}));
  await health.suspect('x');
  await health.suspect('x');
  assert.equal(finds, 1);
});
