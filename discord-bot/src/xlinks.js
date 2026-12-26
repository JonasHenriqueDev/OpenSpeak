// Correção de links para a prévia funcionar no Discord: X/Twitter (fxtwitter.com por
// padrão, só em posts com vídeo), TikTok e reels/posts do Instagram. Cada rede
// tem vários serviços (src/embeds.js) e o bot usa um que esteja entregando a mídia. O envio (resposta ou webhook) fica no bot.js.

import { EMBED_SERVICES } from './embeds.js';

/** Serviços aceitos (menu do painel). */
export const LINK_SERVICES = ['fxtwitter.com', 'fixupx.com', 'vxtwitter.com'];

/** Modos: "responder" tira a prévia original e responde; "substituir" apaga e reenvia como o autor. */
export const LINK_MODES = ['responder', 'substituir'];

/** Alcance: "usuarios" = só quem ativou com /links; "todos" = todo mundo, menos quem desativou. */
export const LINK_SCOPES = ['usuarios', 'todos'];

/** Redes corrigidas (cada servidor escolhe no painel; todas ligadas por padrão). */
export const LINK_NETWORKS = {
  x: { label: 'X/Twitter', emoji: '🐦', description: 'posts com vídeo do x.com/twitter.com → fxtwitter (ou o serviço escolhido)' },
  tiktok: { label: 'TikTok', emoji: '🎵', description: 'vídeos e álbuns de fotos → tnktok, tiktokez ou outro que estiver no ar' },
  instagram: { label: 'Instagram', emoji: '📸', description: 'reels e posts → kkinstagram ou outro que estiver no ar' },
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
const X_LINK = /(?<!url=)(<)?https?:\/\/(?:www\.|mobile\.)?(?:x|twitter)\.com\/(\w{1,15}|i\/web|i)\/status(?:es)?\/(\d{1,25})((?:\/[\w.-]+)*)\/?(?:\?[^\s<>#]*)?(?:#[^\s<>]*)?/gi;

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
 * TikTok: https://(www.|m.|vm.|vt.)tiktok.com/<caminho> (vídeo, foto ou link curto).
 * Links curtos (vm./vt.) viram <serviço>/t/<código>. Rastreio (?…) sai.
 * Grupos: 1 = "<", 2 = subdomínio, 3 = caminho.
 */
const TIKTOK_LINK = /(?<!url=)(<)?https?:\/\/(?:(vm|vt)\.|www\.|m\.)?tiktok\.com\/([\w@.\/-]*[\w\/])(?:\?[^\s<>#]*)?(?:#[^\s<>]*)?/gi;

/**
 * Instagram: reels, posts e IGTV (com ou sem o perfil antes) -> kkinstagram.com, que só pede
 * "uu" antes de instagram.com. Rastreio (?igsh=…) sai. Grupos: 1 = "<", 2 = tipo, 3 = código.
 */
const INSTAGRAM_LINK = /(?<!url=)(<)?https?:\/\/(?:www\.|m\.)?instagram\.com\/(?:[\w.]+\/)?(reels?|p|tv)\/([\w-]+)\/?(?:\?[^\s<>#]*)?(?:#[^\s<>]*)?/gi;

/** Caminho do link no serviço (sem domínio), ou null se não é vídeo, foto ou link curto. */
function tiktokPath(sub, path) {
  if (!sub && !/(^|\/)(video|photo|v|t)\//i.test(path)) return null;
  return `${sub && !/^t\//i.test(path) ? 't/' : ''}${path}`;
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
 * `fixed` (Map "rede:caminho" -> link): link já conferido de cada post. null (nenhum serviço
 * entregou) deixa o original; sem conferência, vale o primeiro serviço da rede. `targets` da resposta são os posts achados ({network, path}), para conferir.
 * Devolve o texto novo e a lista de links trocados (sem repetidos).
 */
export function rewriteLinks(content, settings = DEFAULT_LINK_SETTINGS, { keepX, videoIndex, fixed } = {}) {
  const service = settings.service ?? DEFAULT_LINK_SETTINGS.service;
  const networks = settings.networks ?? DEFAULT_LINK_SETTINGS.networks;
  const links = [];
  const targets = [];
  const keep = (match, angle, network, path, first) => {
    if (angle) return match;
    if (!targets.some(t => t.network === network && t.path === path)) targets.push({ network, path });
    const checked = fixed?.get(`${network}:${path}`);
    if (checked === null) return match;
    const link = checked ?? first;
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
      const path = `${user}/status/${id}${media}`;
      return keep(m, angle, 'x', path, `https://${service}/${path}`);
    });
  }
  if (networks.tiktok) {
    text = text.replace(TIKTOK_LINK, (m, angle, sub, raw) => {
      // Só vídeo, foto ou link curto (vm./vt., /t/…): perfil e página inicial ficam como estão.
      const path = tiktokPath(sub, raw);
      if (!path) return m;
      return keep(m, angle, 'tiktok', path, EMBED_SERVICES.tiktok[0].url(path));
    });
  }
  if (networks.instagram) {
    text = text.replace(INSTAGRAM_LINK, (m, angle, kind, code) => {
      const path = `${kind.toLowerCase()}/${code}/`;
      return keep(m, angle, 'instagram', path, EMBED_SERVICES.instagram[0].url(path));
    });
  }
  return { content: text, links, targets };
}

/** Só X/Twitter (compatibilidade). */
export function rewriteXLinks(content, service = DEFAULT_LINK_SETTINGS.service) {
  return rewriteLinks(content, { service, networks: { x: true, tiktok: false, instagram: false } });
}

/** Limite de texto de uma mensagem no Discord. */
export const MAX_CONTENT = 2000;

/** Um link por linha, sem passar do limite do Discord (os que não cabem ficam de fora). */
export function joinLinks(links) {
  let text = '';
  for (const link of links) if (text.length + link.length < MAX_CONTENT) text += (text && '\n') + link;
  return text;
}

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
