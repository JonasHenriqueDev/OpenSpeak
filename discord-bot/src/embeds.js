// Serviços que corrigem a prévia de links, por rede, em ordem de preferência. O bot confere
// na hora se o serviço entrega a mídia do post e, se não, passa para o próximo (EmbedPicker).
// EmbedHealth testa posts conhecidos de tempos em tempos e avisa quando uma rede fica sem nenhum.

/** Vários destes só mostram a prévia para robôs de chat; os outros visitantes vão para o site original. */
const USER_AGENT = 'Mozilla/5.0 (compatible; FrisquilaBot/1.0; like Discordbot/2.0)';

const at = name => ({ name, url: path => `https://${name}/${path}` });
/** Nem todos conhecem /reels/ e /tv/: /reel/ vale para os três. */
const insta = name => ({ name, url: path => `https://${name}/${path.replace(/^(reels|tv)\//, 'reel/')}` });
const fixembed = site => ({ name: 'fixembed.app', url: path => `https://fixembed.app/embed?url=https://${site}/${path}` });

export const EMBED_SERVICES = {
  x: [
    at('fxtwitter.com'),
    // O vxtwitter só mostra a prévia ao próprio Discord: confere pela API pública dele.
    { ...at('vxtwitter.com'), check: path => `https://api.vxtwitter.com/${path}` },
    at('twitterez.com'),
    at('x.embeds.now'),
    at('mbedfx.app/x'),
    fixembed('x.com'),
    at('fixupx.com'), // mesmo serviço do fxtwitter, em outro domínio
  ],
  tiktok: [
    at('tnktok.com'),
    at('tiktokez.com'),
    at('tiktokfix.com'),
    at('tt.embeds.now'),
    fixembed('www.tiktok.com'), // página própria, mas o vídeo vem do tnktok
    { ...at('kktiktok.com'), albums: false }, // só mostra a primeira foto do álbum
    at('mbedfx.app/tt'),
  ],
  instagram: [
    { name: 'kkinstagram.com', url: path => `https://kkinstagram.com/${path}` },
    insta('oginstagram.com'),
    insta('fxinstagram.com'),
    insta('uuinstagram.com'),
    insta('toinstagram.com'),
    insta('ig.mynameistito.com'),
    insta('embeds.now/instagram.com'),
    insta('mbedfx.app/ig'),
  ],
};

/** Posts públicos com vídeo (em links que só valem com vídeo), para saber se o problema é o serviço ou só um post apagado. */
export const CANARIES = {
  x: ['captainamerica/status/719944021058060289', 'i/status/643211948184596480', 'PererecaPocket/status/2136106068883218710/video/2'],
  tiktok: ['@tiktok/video/7106594312292453675', '@patroxofficial/video/6742501081818877190', '@scout2015/video/6718335390845095173'],
  instagram: ['reel/C6bfaFzIqqR/', 'reel/C73Fe0oh_rV/', 'reel/aye83DjauH/'],
};

/** Menos que isto não é vídeo (o tnktok já devolveu "vídeos" de 20 bytes). */
const MIN_BYTES = { video: 4096, image: 512 };
const MAX_PAGE = 400_000;
const ORIGINAL_SITES = /(^|\.)(x|twitter|tiktok|instagram)\.com$/i;

/** O post pode ser só de fotos? (link curto do TikTok não diz.) */
const mayBeImage = (network, path) => (network === 'instagram' ? /^p\// : network === 'tiktok' ? /(^|\/)photo\/|^t\// : /\/photo\//).test(path);

const isAlbum = path => /(^|\/)photo\//.test(path);

/** O corpo tem pelo menos `min` bytes? Para de baixar assim que souber. */
async function hasBytes(res, min) {
  let size = 0;
  for await (const chunk of res.body ?? []) if ((size += chunk.length) >= min) return true;
  return false;
}

async function readText(res) {
  const decoder = new TextDecoder();
  let text = '';
  for await (const chunk of res.body ?? []) {
    text += decoder.decode(chunk, { stream: true });
    if (text.length > MAX_PAGE) break;
  }
  return text;
}

/** JSON da resposta, ou null se veio erro ou outra coisa. */
async function readJson(res) {
  if (!res.ok) {
    await res.body?.cancel();
    return null;
  }
  try {
    return JSON.parse(await readText(res));
  } catch {
    return null;
  }
}

const unescapeHtml = s => s.replace(/&#x2f;|&#47;/gi, '/').replace(/&quot;|&#34;/gi, '"').replace(/&amp;|&#38;/gi, '&');

function metaContent(html, names) {
  const tags = html.match(/<meta\b[^>]*>/gi) ?? [];
  for (const name of names) {
    const tag = tags.find(t => new RegExp(`(?:property|name)\\s*=\\s*["']${name}["']`, 'i').test(t));
    const value = /content\s*=\s*(?:"([^"]*)"|'([^']*)')/i.exec(tag ?? '');
    if (value?.[1] || value?.[2]) return unescapeHtml(value[1] ?? value[2]);
  }
  return null;
}

/** Endereço de fora da máquina: https e com nome de domínio (o endereço vem da página de terceiros). */
function publicUrl(link, base) {
  try {
    const url = new URL(link, base);
    return url.protocol === 'https:' && /\.[a-z]{2,}$/i.test(url.hostname) ? url.href : null;
  } catch {
    return null;
  }
}

/** Escolhe, para cada link, o primeiro serviço que está entregando a mídia. */
export class EmbedPicker {
  constructor({ fetch: fetchFn = globalThis.fetch, services = EMBED_SERVICES, timeoutMs = 8000, hedgeMs = 3000, limitMs = 20_000,
    ttlMs = 10 * 60_000, max = 300, now = Date.now, log = () => {} } = {}) {
    Object.assign(this, { fetch: fetchFn, services, timeoutMs, hedgeMs, limitMs, ttlMs, max, now, log });
    this.cache = new Map(); // rede:caminho:preferido -> { at, pending }
    this.failing = new Map(); // serviço -> até quando fica no fim da fila
  }

  /** Link corrigido e conferido, ou null se nenhum serviço entregou. Só acerto fica em cache. */
  link(network, path, preferred) {
    const key = `${network}:${path}:${preferred ?? ''}`;
    const hit = this.cache.get(key);
    if (hit && this.now() - hit.at < this.ttlMs) return hit.pending;
    const pending = this.find(network, path, preferred).then(s => s?.url(path) ?? null);
    const entry = { at: this.now(), pending };
    this.cache.delete(key);
    this.cache.set(key, entry);
    pending.then(url => { if (url === null && this.cache.get(key) === entry) this.cache.delete(key); });
    while (this.cache.size > this.max) this.cache.delete(this.cache.keys().next().value);
    return pending;
  }

  /** Fila: o preferido primeiro, os que falharam há pouco no fim. */
  queue(network, path, preferred) {
    let list = this.services[network].filter(s => s.albums !== false || !isAlbum(path));
    if (preferred && !list.some(s => s.name === preferred)) list = [at(preferred), ...list];
    const rank = s => ((this.failing.get(s.name) ?? 0) > this.now() ? 2 : s.name === preferred ? 0 : 1);
    return list.map((s, i) => ({ s, i })).sort((a, b) => rank(a.s) - rank(b.s) || a.i - b.i).map(e => e.s);
  }

  /**
   * Tenta um por vez; o próximo entra quando o atual falha ou demora mais que `hedgeMs`.
   * Vídeo ganha na hora. Só foto precisa de dois serviços concordando (ou do fim da fila),
   * porque alguns mostram só a capa de um vídeo.
   */
  find(network, path, preferred) {
    const queue = this.queue(network, path, preferred);
    const allowImage = mayBeImage(network, path);
    const stop = new AbortController();
    const failed = [];
    const waiting = new Set(); // sem resposta ainda
    const images = [];
    return new Promise(resolve => {
      let next = 0, running = 0, timer = null, done = false;
      const finish = service => {
        if (done) return;
        done = true;
        clearTimeout(timer);
        clearTimeout(limit);
        stop.abort(); // larga os outros
        // Outro serviço entregou este mesmo post: a falha é de quem falhou, não do post.
        if (service) {
          this.failing.delete(service.name);
          // Quem começou antes e ainda não respondeu é lento: também vai para o fim.
          const order = s => queue.indexOf(s);
          for (const s of [...failed, ...[...waiting].filter(w => order(w) < order(service))]) {
            this.failing.set(s.name, this.now() + this.ttlMs);
            this.log(`links: ${s.name} não entregou ${network} ${path}; usei ${service.name}`);
          }
        }
        resolve(service);
      };
      const limit = setTimeout(() => finish(images[0] ?? null), this.limitMs);
      const start = () => {
        clearTimeout(timer);
        if (done) return;
        const service = queue[next++];
        if (!service) return void (running === 0 && finish(images[0] ?? null));
        running++;
        waiting.add(service);
        timer = setTimeout(start, this.hedgeMs);
        this.delivers(service, path, stop.signal).catch(() => null).then(kind => {
          running--;
          waiting.delete(service);
          if (done) return;
          if (kind === 'video') return finish(service);
          if (kind === 'image' && allowImage) {
            images.push(service);
            if (images.length >= 2) return finish(images[0]);
          } else failed.push(service);
          start();
        });
      };
      start();
    });
  }

  get(url, signal) {
    return this.fetch(url, { signal: AbortSignal.any([signal, AbortSignal.timeout(this.timeoutMs)]), headers: { 'user-agent': USER_AGENT } });
  }

  /** O que o serviço entrega para este post: 'video', 'image' ou null. */
  async delivers(service, path, signal) {
    if (service.check) {
      const res = await this.get(service.check(path), signal);
      const urls = (await readJson(res))?.mediaURLs ?? [];
      const video = urls.find(u => /\.mp4(\?|$)/i.test(u));
      return this.media(video ?? urls[0], video ? 'video' : 'image', signal);
    }
    const res = await this.get(service.url(path), signal);
    const type = res.headers.get('content-type') ?? '';
    const direct = /^(video|image)\//i.exec(type)?.[1].toLowerCase();
    if (res.ok && direct) return await hasBytes(res, MIN_BYTES[direct]) ? direct : null; // o kk* manda a mídia direto
    if (!res.ok || !/^text\/html/i.test(type) || ORIGINAL_SITES.test(new URL(res.url || service.url(path)).hostname)) {
      await res.body?.cancel();
      return null;
    }
    const html = await readText(res);
    const base = res.url || service.url(path);
    const video = metaContent(html, ['og:video', 'og:video:url', 'og:video:secure_url', 'twitter:player:stream']);
    if (video) return this.media(video, 'video', signal, base);
    const post = await this.activity(html, base, signal);
    if (post) return this.media(post.url, post.kind, signal, base);
    return this.media(metaContent(html, ['og:image', 'twitter:image']), 'image', signal, base);
  }

  /** Prévia no formato do Mastodon (fxtwitter, fixembed): o Discord lê a mídia em /api/v1/statuses/ID. */
  async activity(html, base, signal) {
    const tag = (html.match(/<link\b[^>]*>/gi) ?? []).find(t => /application\/activity\+json/i.test(t));
    const href = /href\s*=\s*["']([^"']+)/i.exec(tag ?? '')?.[1];
    const url = href && publicUrl(`/api/v1/statuses/${unescapeHtml(href).split('/').pop()}`, base);
    if (!url) return null;
    const res = await this.get(url, signal);
    const media = (await readJson(res))?.media_attachments ?? [];
    const video = media.find(m => m.type === 'video' || m.type === 'gifv');
    const chosen = video ?? media[0];
    return chosen ? { url: chosen.url, kind: video ? 'video' : 'image' } : null;
  }

  /** Baixa o começo da mídia: existe, é do tipo certo e não está vazia? */
  async media(link, kind, signal, base) {
    const url = link && publicUrl(link, base);
    if (!url) return null;
    const res = await this.get(url, signal);
    const type = res.headers.get('content-type') ?? '';
    // Alguns põem fotos em og:video: vale o tipo do arquivo.
    const real = /^image\//i.test(type) ? 'image' : /^(video\/|application\/octet-stream)/i.test(type) ? kind : null;
    if (!res.ok || !real) {
      await res.body?.cancel();
      return null;
    }
    return await hasBytes(res, MIN_BYTES[real]) ? real : null;
  }
}

/**
 * Vigia se cada rede ainda tem algum serviço funcionando. Avisa uma vez quando todos caem
 * (confirmado em duas conferências) e uma vez quando volta. `down` é guardado por quem usa,
 * para não repetir o aviso depois de reiniciar. `notify(network, isDown)` devolve true se avisou.
 */
export class EmbedHealth {
  constructor({ picker, down = {}, notify, save = () => {}, canaries = CANARIES, confirmMs = 5 * 60_000, gapMs = 10 * 60_000, now = Date.now,
    wait = ms => new Promise(r => setTimeout(r, ms).unref?.()) }) {
    Object.assign(this, { picker, down, notify, save, canaries, confirmMs, gapMs, now, wait });
    this.checkedAt = new Map(); // rede -> fim da última conferência
    this.running = new Map(); // rede -> conferência em andamento
  }

  async works(network) {
    for (const path of this.canaries[network]) if (await this.picker.find(network, path)) return true;
    return false;
  }

  /** Um link falhou em todos: confere a rede, sem repetir se acabou de conferir. */
  async suspect(network) {
    if (this.now() - (this.checkedAt.get(network) ?? -Infinity) >= this.gapMs) await this.check(network);
  }

  check(network) {
    let pending = this.running.get(network);
    if (!pending) {
      pending = this.run(network).finally(() => {
        this.running.delete(network);
        this.checkedAt.set(network, this.now());
      });
      this.running.set(network, pending);
    }
    return pending;
  }

  async run(network) {
    let ok = await this.works(network);
    if (!ok && !this.down[network]) {
      await this.wait(this.confirmMs); // queda passageira não vira aviso
      ok = await this.works(network);
    }
    if (ok === !this.down[network]) return ok;
    // Aviso que não saiu não conta: tenta de novo na próxima conferência.
    if (await this.notify(network, !ok)) {
      if (ok) delete this.down[network];
      else this.down[network] = Date.now();
      this.save();
    }
    return ok;
  }

  async checkAll(networks = Object.keys(this.canaries)) {
    for (const network of networks) await this.check(network); // uma por vez: a VM é pequena
  }
}
