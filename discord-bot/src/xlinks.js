// Correção de links para a prévia funcionar no Discord: X/Twitter (fxtwitter.com por
// padrão, só em posts com vídeo), TikTok (kktiktok.com ou tnktok.com, o que
// estiver entregando o vídeo; álbuns de fotos no tnktok.com) e reels/posts do Instagram (kkinstagram.com). O envio (resposta ou webhook) fica no bot.js.

/** Serviços aceitos (menu do painel). */
export const LINK_SERVICES = ['fxtwitter.com', 'fixupx.com', 'vxtwitter.com'];

/** Modos: "responder" tira a prévia original e responde; "substituir" apaga e reenvia como o autor. */
export const LINK_MODES = ['responder', 'substituir'];

/** Alcance: "usuarios" = só quem ativou com /links; "todos" = todo mundo, menos quem desativou. */
export const LINK_SCOPES = ['usuarios', 'todos'];

/** Redes corrigidas (cada servidor escolhe no painel; todas ligadas por padrão). */
export const LINK_NETWORKS = {
  x: { label: 'X/Twitter', emoji: '🐦', description: 'posts com vídeo do x.com/twitter.com → fxtwitter (ou o serviço escolhido)' },
  tiktok: { label: 'TikTok', emoji: '🎵', description: 'vídeos → kktiktok.com ou tnktok.com (o que estiver no ar), álbuns de fotos → tnktok.com' },
  instagram: { label: 'Instagram', emoji: '📸', description: 'reels e posts → kkinstagram.com' },
};

export const DEFAULT_LINK_SETTINGS = Object.freeze({
  enabled: false, mode: 'responder', service: 'fxtwitter.com', scope: 'usuarios',
  networks: Object.freeze({ x: true, tiktok: true, instagram: true }),
});

/**
 * Corrige os links desta pessoa neste servidor? `userChoice`: true (ativou com
 * /links), false (desativou) ou undefined (nunca escolheu = desligado, exceto no alcance "todos").
 */
export function linksApplyTo(settings, userChoice) {
  if (!settings.enabled || userChoice === false) return false;
  return userChoice === true || settings.scope === 'todos';
}

/**
 * Post do X/Twitter: https://(www.|mobile.)x.com|twitter.com/<usuario>/status/<id>[/photo/1 ...][?s=20][#...]
 * Grupos: 1 = "<" antes (link sem prévia, de propósito), 2 = usuário, 3 = id, 4 = resto do caminho.
 * A query e o fragmento (rastreio: ?s=20, ?t=...) são descartados.
 */
const X_LINK = /(<)?https?:\/\/(?:www\.|mobile\.)?(?:x|twitter)\.com\/(\w{1,15}|i\/web|i)\/status(?:es)?\/(\d{1,25})((?:\/[\w.-]+)*)\/?(?:\?[^\s<>#]*)?(?:#[^\s<>]*)?/gi;

/** Junta as configurações de um servidor com o padrão (tudo desligado). */
export function linkSettings(saved) {
  const out = { ...DEFAULT_LINK_SETTINGS };
  if (typeof saved?.enabled === 'boolean') out.enabled = saved.enabled;
  if (LINK_MODES.includes(saved?.mode)) out.mode = saved.mode;
  if (LINK_SERVICES.includes(saved?.service)) out.service = saved.service;
  if (LINK_SCOPES.includes(saved?.scope)) out.scope = saved.scope;
  out.networks = { ...DEFAULT_LINK_SETTINGS.networks };
  for (const n of Object.keys(LINK_NETWORKS)) if (typeof saved?.networks?.[n] === 'boolean') out.networks[n] = saved.networks[n];
  return out;
}

/**
 * TikTok: https://(www.|m.|vm.|vt.)tiktok.com/<caminho> (vídeo, foto ou link curto) -> kktiktok.com
 * ou tnktok.com, o que o TikTokHostChecker confirmar. Nenhum dos dois é estável: o tnktok às
 * vezes devolve um "vídeo" de 20 bytes que não toca, e o kktiktok já ficou fora do ar (504).
 * Links /photo/ vão sempre para o tnktok, porque o kktiktok só mostra a primeira foto do álbum.
 * Links curtos (vm./vt.) viram <serviço>/t/<código>. Rastreio (?…) sai.
 * Grupos: 1 = "<", 2 = subdomínio, 3 = caminho.
 */
const TIKTOK_LINK = /(<)?https?:\/\/(?:(vm|vt)\.|www\.|m\.)?tiktok\.com\/([\w@.\/-]*[\w\/])(?:\?[^\s<>#]*)?(?:#[^\s<>]*)?/gi;

/**
 * Instagram: reels, posts e IGTV (com ou sem o perfil antes) -> kkinstagram.com, que só pede
 * "uu" antes de instagram.com. Rastreio (?igsh=…) sai. Grupos: 1 = "<", 2 = tipo, 3 = código.
 */
const INSTAGRAM_LINK = /(<)?https?:\/\/(?:www\.|m\.)?instagram\.com\/(?:[\w.]+\/)?(reels?|p|tv)\/([\w-]+)\/?(?:\?[^\s<>#]*)?(?:#[^\s<>]*)?/gi;

/** Serviços de vídeo do TikTok, e o usado quando nenhum pôde ser confirmado. */
export const TIKTOK_HOSTS = ['kktiktok.com', 'tnktok.com'];
const TIKTOK_FALLBACK = 'tnktok.com';

/** Caminho do link no serviço (sem domínio), ou null se não é vídeo, foto ou link curto. */
function tiktokPath(sub, path) {
  if (!sub && !/(^|\/)(video|photo|v|t)\//i.test(path)) return null;
  return `${sub && !/^t\//i.test(path) ? 't/' : ''}${path}`;
}

const isTikTokAlbum = path => /(^|\/)photo\//i.test(path);

/** Caminhos do TikTok que precisam de escolha de serviço (sem os entre < >, álbuns ou repetidos). */
export function tiktokPaths(content) {
  const paths = [];
  for (const [, angle, sub, raw] of String(content ?? '').matchAll(TIKTOK_LINK)) {
    const path = angle ? null : tiktokPath(sub, raw);
    if (path && !isTikTokAlbum(path) && !paths.includes(path)) paths.push(path);
  }
  return paths;
}

/**
 * Descobre qual serviço está entregando o vídeo agora: pede o link a todos ao mesmo tempo e
 * fica com o primeiro que devolver um vídeo de verdade (direto ou pelo og:video da página).
 * `host(path)` devolve o domínio ou null (nenhum confirmou). Só acerto fica em cache.
 */
export class TikTokHostChecker {
  constructor({ fetch: fetchFn = globalThis.fetch, timeoutMs = 8000, ttlMs = 10 * 60_000, max = 200, now = Date.now } = {}) {
    Object.assign(this, { fetch: fetchFn, timeoutMs, ttlMs, max, now });
    this.cache = new Map(); // caminho -> { at, pending: Promise<string|null> }
  }

  host(path) {
    const hit = this.cache.get(path);
    if (hit && this.now() - hit.at < this.ttlMs) return hit.pending;
    const pending = this.lookup(path);
    const entry = { at: this.now(), pending };
    this.cache.delete(path);
    this.cache.set(path, entry);
    pending.then(h => { if (h === null && this.cache.get(path) === entry) this.cache.delete(path); });
    while (this.cache.size > this.max) this.cache.delete(this.cache.keys().next().value);
    return pending;
  }

  async lookup(path) {
    const stop = new AbortController(); // achou um: larga os outros
    const signal = AbortSignal.any([stop.signal, AbortSignal.timeout(this.timeoutMs)]);
    try {
      return await Promise.any(TIKTOK_HOSTS.map(async host => {
        if (!await this.delivers(`https://${host}/${path}`, signal)) throw new Error('sem vídeo');
        return host;
      }));
    } catch {
      return null;
    } finally {
      stop.abort();
    }
  }

  async delivers(url, signal, page = true) {
    // Sem "Discordbot" no nome, esses serviços mandam para o site em vez de entregar a prévia.
    const res = await this.fetch(url, { signal, headers: { 'user-agent': 'FrisquilaBot/1.0 (link preview; like Discordbot)' } });
    const type = res.headers.get('content-type') ?? '';
    if (res.ok && /^video\//i.test(type)) return hasBytes(res, MIN_VIDEO_BYTES);
    if (!res.ok || !page || !/^text\/html/i.test(type)) {
      await res.body?.cancel();
      return false;
    }
    const tag = /<meta[^>]*property="og:video"[^>]*>/i.exec(await res.text())?.[0];
    const video = /content="(https:\/\/[^"]+)"/i.exec(tag ?? '')?.[1].replaceAll('&amp;', '&');
    return video ? this.delivers(video, signal, false) : false;
  }
}

/** Menos que isto não é vídeo (o tnktok já devolveu "vídeos" de 20 bytes). */
const MIN_VIDEO_BYTES = 4096;

/** O corpo tem pelo menos `min` bytes? Para de baixar assim que souber. */
async function hasBytes(res, min) {
  let size = 0;
  for await (const chunk of res.body ?? []) if ((size += chunk.length) >= min) return true;
  return false;
}

/** Ids dos posts do X no texto (sem os entre < >, sem repetidos). */
export function xStatusIds(content) {
  const ids = [];
  for (const m of String(content ?? '').matchAll(X_LINK)) if (!m[1] && !ids.includes(m[3])) ids.push(m[3]);
  return ids;
}

/**
 * O post (resposta da API do fxtwitter, campo `tweet`) tem vídeo ou GIF, nele ou no post
 * citado? Só esses precisam do fxtwitter: imagem e texto o Discord já mostra com o link original.
 */
export function tweetHasVideo(tweet) {
  const videos = t => (Array.isArray(t?.media?.videos) && t.media.videos.length > 0)
    || (Array.isArray(t?.media?.all) && t.media.all.some(m => m?.type === 'video' || m?.type === 'gif'));
  return videos(tweet) || videos(tweet?.quote);
}

/**
 * Posição (a partir de 1) do primeiro vídeo ou GIF quando o post mistura mídias e começa
 * por foto; 0 nos outros casos. O Discord só mostra a primeira mídia desses posts, então o
 * link precisa apontar para o vídeo (/video/N, em que N conta as fotos também).
 */
export function tweetVideoIndex(tweet) {
  const all = Array.isArray(tweet?.media?.all) ? tweet.media.all : [];
  const i = all.findIndex(m => m?.type === 'video' || m?.type === 'gif');
  return i > 0 ? i + 1 : 0;
}

/**
 * Pergunta à API pública do fxtwitter se um post tem vídeo, com cache. `hasVideo(id)` devolve
 * true, false ou null (não deu para saber: API fora, post apagado/privado), e null conta como
 * "troca" para não perder a prévia de um vídeo. `videoIndex(id)`: ver tweetVideoIndex.
 */
export class XMediaChecker {
  constructor({ fetch: fetchFn = globalThis.fetch, timeoutMs = 4000, max = 500 } = {}) {
    this.fetch = fetchFn;
    this.timeoutMs = timeoutMs;
    this.max = max;
    this.cache = new Map(); // id -> Promise<{ video, index }|null>
  }

  async hasVideo(id) {
    return (await this.info(id))?.video ?? null;
  }

  async videoIndex(id) {
    return (await this.info(id))?.index ?? 0;
  }

  info(id) {
    let pending = this.cache.get(id);
    if (!pending) {
      pending = this.lookup(id);
      this.cache.set(id, pending);
      // Falha não fica em cache: tenta de novo na próxima vez.
      pending.then(v => { if (v === null) this.cache.delete(id); });
      while (this.cache.size > this.max) this.cache.delete(this.cache.keys().next().value);
    }
    return pending;
  }

  async lookup(id) {
    try {
      const res = await this.fetch(`https://api.fxtwitter.com/status/${id}`, {
        signal: AbortSignal.timeout(this.timeoutMs),
        headers: { accept: 'application/json', 'user-agent': 'FrisquilaBot/1.0' },
      });
      if (!res.ok) return null;
      const data = await res.json();
      return data?.tweet ? { video: tweetHasVideo(data.tweet), index: tweetVideoIndex(data.tweet) } : null;
    } catch {
      return null;
    }
  }
}

/**
 * Troca os links das redes ligadas. Links entre < > ficam como estão (o autor pediu
 * para não ter prévia), assim como os posts do X cujo id está em `keepX` (sem vídeo).
 * `videoIndex` (Map id -> N): posts que começam por foto ganham /video/N, a não ser que o
 * link já aponte para uma mídia (link copiado do vídeo sempre leva a um vídeo).
 * `tiktokHost` (Map caminho -> domínio): serviço confirmado para cada vídeo do TikTok.
 * Devolve o texto novo e a lista de links trocados (sem repetidos).
 */
export function rewriteLinks(content, settings = DEFAULT_LINK_SETTINGS, { keepX, videoIndex, tiktokHost } = {}) {
  const service = settings.service ?? DEFAULT_LINK_SETTINGS.service;
  const networks = settings.networks ?? DEFAULT_LINK_SETTINGS.networks;
  const links = [];
  const keep = (match, angle, link) => {
    if (angle) return match;
    if (!links.includes(link)) links.push(link);
    return link;
  };
  let text = String(content ?? '');
  if (networks.x) {
    text = text.replace(X_LINK, (m, angle, user, id, rest) => {
      if (keepX?.has(id)) return m;
      const first = videoIndex?.get(id) ?? 0;
      const asked = /^\/video\/(\d+)$/i.exec(rest);
      // Sem mídia no link, ou /video/N que na verdade é uma das fotos antes do vídeo.
      const media = first && (!rest || (asked && Number(asked[1]) < first)) ? `/video/${first}` : rest;
      return keep(m, angle, `https://${service}/${user}/status/${id}${media}`);
    });
  }
  if (networks.tiktok) {
    text = text.replace(TIKTOK_LINK, (m, angle, sub, raw) => {
      // Só vídeo, foto ou link curto (vm./vt., /t/…): perfil e página inicial ficam como estão.
      const path = tiktokPath(sub, raw);
      if (!path) return m;
      const host = isTikTokAlbum(path) ? 'tnktok.com' : tiktokHost?.get(path) ?? TIKTOK_FALLBACK;
      return keep(m, angle, `https://${host}/${path}`);
    });
  }
  if (networks.instagram) {
    text = text.replace(INSTAGRAM_LINK, (m, angle, kind, code) => keep(m, angle, `https://kkinstagram.com/${kind.toLowerCase()}/${code}/`));
  }
  return { content: text, links };
}

/** Só X/Twitter (compatibilidade). */
export function rewriteXLinks(content, service = DEFAULT_LINK_SETTINGS.service) {
  return rewriteLinks(content, { service, networks: { x: true, tiktok: false, instagram: false } });
}

/** Limite de texto de uma mensagem no Discord. */
export const MAX_CONTENT = 2000;

/**
 * Como corrigir a mensagem: 'webhook' (apaga e reenvia como o autor), 'reply'
 * (tira a prévia e responde) ou null (sem permissão para nada).
 * O modo "substituir" cai na resposta quando o webhook perderia algo: resposta a
 * outra mensagem, anexos/figurinhas/enquete, texto longo demais ou falta de permissão.
 */
export function chooseLinkAction({ mode, isReply, hasExtras, contentLength, canWebhook, canDelete, canSend }) {
  if (mode === 'substituir' && !isReply && !hasExtras && contentLength <= MAX_CONTENT && canWebhook && canDelete)
    return 'webhook';
  return canSend ? 'reply' : null;
}

/** Nome de webhook: 1 a 80 caracteres e sem "discord"/"clyde" (o Discord recusa). */
export function webhookName(name) {
  const clean = String(name ?? '').replace(/discord/gi, 'disc​ord').replace(/clyde/gi, 'cly​de').trim();
  return (clean || 'Alguém').slice(0, 80);
}
