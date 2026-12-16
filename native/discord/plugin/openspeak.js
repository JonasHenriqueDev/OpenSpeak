// @description Transmite tela ou janela pelo OpenSpeak (H.264 com NVENC) para quem está no seu canal de voz
// @version 0.1.0
// @author JonasHenriqueDev
// @platform windows-x86_64
// @permissions gateway gateway-send discord-read native
// @ts-check
/// <reference path="./phoenix.d.ts" />

// Plugin do Sunbird que usa a transmissão do OpenSpeak dentro do Discord Phoenix.
//  - Botão "Transmitir" ao lado do Mutar, que abre a janela do OpenSpeak (do motor): telas
//    e janelas com prévia, qualidade, som, e as transmissões de quem está no mesmo canal de
//    voz. Sem o motor, um painel do Sunbird mostra o problema e o botão de tentar de novo.
//  - Lê o canal de voz atual e quem está nele pelos eventos do gateway.
//  - O motor (captura, NVENC, WebRTC) é o openspeak-discord.exe, aberto pela biblioteca
//    nativa (openspeak_sunbird.dll) e falando com ela por pipes.
//  - Cada canal de voz é uma sala isolada no servidor do OpenSpeak (DISCORD_ROOMS), e só
//    quem está no canal assiste sem pedir.
// O Go Live do Discord continua como está: substituí-lo exigiria um gancho nativo que
// quebraria a cada versão do Phoenix.

// A instalação (native/discord/install.ps1) põe a DLL em sunbird/native/<sha256>.dll e
// escreve o hash aqui; com a cópia local, o Sunbird nunca baixa da URL.
const DLL_SHA256 = "0000000000000000000000000000000000000000000000000000000000000000";
const DLL_URL = "https://github.com/JonasHenriqueDev/OpenSpeak/releases/download/sunbird-plugin/openspeak_sunbird.dll";
const POLL_MS = 250;

const settings = phoenix.settings.define({
  server: {
    type: "text",
    title: "Servidor do OpenSpeak",
    description: "Precisa ter salas do Discord (servidor nativo atualizado).",
    default: "wss://openspeak.duckdns.org/ws",
    onChange: () => sendHello(),
  },
  helper: {
    type: "text",
    title: "Caminho do openspeak-discord.exe",
    description: "Variáveis como %LOCALAPPDATA% valem.",
    default: "%LOCALAPPDATA%\\OpenSpeak-Discord\\openspeak-discord.exe",
    onChange: () => restartHelper(),
  },
});

// ------------------------------------------------------------------ estado

/** @type {number | null} */
let lib = null;
let alive = true;
/** @type {string | null} */
let myId = null;
let myName = "";
/** Canal de voz de cada usuário visto: userId -> {guild, channel}. */
const voice = new Map();
/** Sala enviada ao motor por último ("guild:canal" ou ""), e os membros. */
let sentRoom = null;
let sentMembers = "";
/** Último estado do motor (evento `state`). */
let engine = {
  connected: false, connecting: false, room: "", error: "", live: null,
  streams: [], watching: "", watchingStatus: "",
};
/** @type {{screens: {key: string, label: string}[], windows: {key: string, label: string}[]}} */
let sources = { screens: [], windows: [] };
let chosenSource = phoenix.storage.get("source") ?? "";
let quality = phoenix.storage.get("quality") ?? "720p30";
let audio = phoenix.storage.get("audio") ?? true;
let lastError = "";
let helperProblem = "";
/** @type {Phoenix.FloatingPanelHandle | null} */
let panel = null;

// ------------------------------------------------------------------ motor

/** Último erro registrado por função nativa, para não repetir o mesmo a cada poll. */
const loggedErrors = new Map();

/**
 * Chama uma função da DLL. O Sunbird converte o argumento para string e recusa
 * `undefined` ("Error converting from js 'undefined' into type 'string'"), então
 * funções sem argumento (poll, stop) recebem "".
 * @param {string} name
 * @param {string} [arg]
 */
function call(name, arg = "") {
  if (lib === null || !phoenix.native) return undefined;
  try {
    const result = phoenix.native.call(lib, name, typeof arg === "string" ? arg : String(arg ?? ""));
    loggedErrors.delete(name);
    return result;
  } catch (err) {
    const text = String(err);
    if (loggedErrors.get(name) !== text) {
      loggedErrors.set(name, text);
      phoenix.log.error("OpenSpeak:", name, text);
    }
    return undefined;
  }
}

function send(command) {
  return call("send", JSON.stringify(command)) === "ok";
}

function startHelper() {
  const result = call("start", settings.helper) ?? "erro: biblioteca nativa indisponível";
  helperProblem = result === "ok" ? "" : result.replace(/^erro: /, "");
  if (!helperProblem) {
    sentRoom = null; // o motor novo não sabe de nada
    sendHello();
    syncRoom();
  }
  render();
}

function restartHelper() {
  call("stop");
  startHelper();
}

function sendHello() {
  if (!myId) return;
  send({ cmd: "hello", server: settings.server, userId: myId, nickname: myName });
}

/** Sala do canal de voz em que estou e quem está nele. */
function currentRoom() {
  const mine = myId ? voice.get(myId) : undefined;
  if (!mine) return { room: "", members: [] };
  const members = [];
  for (const [user, where] of voice)
    if (where.channel === mine.channel) members.push(user);
  return { room: `${mine.guild ?? "dm"}:${mine.channel}`, members };
}

function syncRoom() {
  if (!myId || helperProblem || lib === null) return;
  const { room, members } = currentRoom();
  const list = members.sort().join(",");
  if (room !== sentRoom) {
    if (send({ cmd: "room", room, members })) {
      sentRoom = room;
      sentMembers = list;
    }
  } else if (list !== sentMembers) {
    if (send({ cmd: "members", members })) sentMembers = list;
  }
}

async function pollLoop() {
  let failures = 0;
  while (alive) {
    const raw = lib === null || helperProblem ? undefined : call("poll");
    // Falhou (ou nem dá para chamar): espera mais a cada vez, até 5 s, em vez de
    // tentar 4 vezes por segundo.
    failures = raw === undefined ? Math.min(failures + 1, 20) : 0;
    if (raw) {
      let events = [];
      try {
        events = JSON.parse(raw);
      } catch {
        events = [];
      }
      for (const event of events) handleEvent(event);
    }
    await phoenix.sleep(failures ? Math.min(POLL_MS * failures, 5000) : POLL_MS);
  }
}

function handleEvent(event) {
  switch (event.ev) {
    case "state": {
      const wasLive = !!engine.live;
      engine = event;
      if (!!engine.live !== wasLive) updateButton();
      render();
      break;
    }
    case "sources":
      sources = { screens: event.screens ?? [], windows: event.windows ?? [] };
      if (!allSources().some((s) => s.key === chosenSource))
        chosenSource = allSources()[0]?.key ?? "";
      render();
      break;
    case "error":
      lastError = event.message ?? "Erro desconhecido.";
      if (!event.panel) phoenix.ui.toast(`OpenSpeak: ${lastError}`); // com o painel aberto, ele mostra
      render();
      break;
    case "exited":
      helperProblem = "o motor fechou. Abra o painel para reiniciar.";
      engine = { ...engine, connected: false, connecting: false, live: null, streams: [], watching: "" };
      updateButton();
      render();
      if (page) openPage(); // a página não se atualiza sozinha
      break;
  }
}

// ------------------------------------------------------------------ voz

function trackVoice(state, guild) {
  const user = state?.user_id ?? state?.member?.user?.id;
  if (!user) return;
  const g = state.guild_id ?? guild ?? null;
  if (state.channel_id) voice.set(String(user), { guild: g ? String(g) : null, channel: String(state.channel_id) });
  else voice.delete(String(user));
}

/** Estados de voz soltos, em `voice_states`, em listas ou em `guilds`. */
function readVoice(json, guild) {
  if (!json || typeof json !== "object") return;
  if (Array.isArray(json)) {
    for (const item of json) readVoice(item, guild);
    return;
  }
  const g = json.guild_id ?? (json.voice_states ? json.id : undefined) ?? guild;
  if (json.user_id) trackVoice(json, g);
  if (json.voice_states) readVoice(json.voice_states, g);
  if (json.guilds) readVoice(json.guilds, undefined);
}

function onVoiceChange() {
  syncRoom();
  render();
}

function listen(name, fn) {
  const sig = phoenix.gateway[name];
  if (!sig) {
    phoenix.log.warn(`OpenSpeak: evento ${name} indisponível nesta versão`);
    return;
  }
  phoenix.on(sig, (payload) => {
    try {
      fn(payload);
    } catch (err) {
      phoenix.log.error(`OpenSpeak: ${name}:`, String(err));
    }
  });
}

listen("ready", (ready) => {
  if (ready?.user?.id) setMe(ready.user);
});
listen("readySupplemental", (payload) => {
  // Todas as chamadas dos servidores no login: substitui o que havia.
  for (const [user, where] of [...voice]) if (where.guild) voice.delete(user);
  readVoice(payload, undefined);
  onVoiceChange();
});
listen("guildCreate", (guild) => {
  readVoice(guild, undefined);
  onVoiceChange();
});
listen("voiceStateUpdate", (state) => {
  trackVoice(state, undefined);
  onVoiceChange();
});
listen("voiceStateUpdateBatch", (payload) => {
  readVoice(payload, undefined);
  onVoiceChange();
});
listen("passiveUpdateV2", (payload) => {
  const guild = payload?.guild_id;
  if (!guild) return;
  for (const state of payload.updated_voice_states ?? []) trackVoice(state, guild);
  for (const user of payload.removed_voice_states ?? [])
    if (voice.get(String(user))?.guild === String(guild)) voice.delete(String(user));
  onVoiceChange();
});
listen("callCreate", (dmCall) => {
  readVoice(dmCall, undefined);
  onVoiceChange();
});
listen("callDelete", (dmCall) => {
  if (dmCall?.unavailable) return;
  for (const [user, where] of [...voice]) if (where.channel === String(dmCall?.channel_id)) voice.delete(user);
  onVoiceChange();
});

// O meu próprio Voice State Update (op 4) diz na hora quando entro ou saio de um canal.
phoenix.gateway.onSend(4, (payload) => {
  if (myId) {
    if (payload.channel_id) voice.set(myId, { guild: payload.guild_id ?? null, channel: String(payload.channel_id) });
    else voice.delete(myId);
    onVoiceChange();
  }
});

function setMe(user) {
  const changed = myId !== String(user.id);
  myId = String(user.id);
  myName = user.global_name || user.username || "Discord";
  if (changed) {
    sendHello();
    syncRoom();
  }
}

// ------------------------------------------------------------------ interface

const ICON =
  '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"><path d="M4 4h16a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2h-6v2h3v2H7v-2h3v-2H4a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2Zm0 2v9h16V6H4Zm8 1.5 4 3.5h-2.5v3h-3v-3H8l4-3.5Z"/></svg>';
const LIVE_TINT = 0xff23a55a;

const button = phoenix.ui.addAccountButton({
  icon: ICON,
  label: "Transmitir com o OpenSpeak",
  onPress: () => togglePanel(),
});

function updateButton() {
  button.update({
    label: engine.live ? "Transmitindo pelo OpenSpeak" : "Transmitir com o OpenSpeak",
    tint: engine.live ? LIVE_TINT : null,
  });
}

function allSources() {
  return [...sources.screens, ...sources.windows];
}

// O painel flutuante (showFloatingPanel) só existe nas versões do Sunbird depois da 0.8.4;
// nas anteriores o painel vira uma página (openPage), que só tem texto e botões e não se
// atualiza sozinha: ela é reaberta depois de cada ação feita nela.
const FLOATING = typeof phoenix.ui.showFloatingPanel === "function";

/** @type {Phoenix.PageHandle | null} */
let page = null;
let pageSignature = "";

function togglePanel() {
  // Com o motor rodando, o painel é a janela do próprio OpenSpeak (com as prévias das
  // telas e janelas); o painel/página do Sunbird fica para quando o motor não abre.
  if (lib !== null && !helperProblem && send({ cmd: "panel" })) return;
  if (!FLOATING) return togglePage();
  if (panel) {
    panel.close();
    panel = null;
    return;
  }
  if (helperProblem) retry(); // tenta de novo ao abrir
  send({ cmd: "sources" });
  send({ cmd: "state" });
  const saved = phoenix.storage.get("panelAt");
  panel = phoenix.ui.showFloatingPanel({
    title: "OpenSpeak",
    sections: sections(),
    width: 380,
    x: saved?.x,
    y: saved?.y,
    onClose: () => {
      panel = null;
    },
    onMove: (x, y) => phoenix.storage.set("panelAt", { x, y }),
  });
}

function render() {
  if (panel && !panel.update({ sections: sections() })) panel = null;
}

// ---------------------------------------------- página (Sunbird sem painel flutuante)

/** O botão da conta sempre abre a página de novo: sem onClose, não dá para saber se o
 *  usuário já saiu dela com o Voltar. */
function togglePage() {
  if (helperProblem) retry();
  send({ cmd: "sources" });
  send({ cmd: "state" });
  openPage();
  // As telas, janelas e o estado do motor chegam logo depois: uma única atualização.
  setTimeout(() => {
    if (page && pageSections().signature !== pageSignature) openPage();
  }, 800);
}

function openPage() {
  if (page) {
    try {
      page.close();
    } catch (_) {
      // já fechada pelo Voltar
    }
  }
  const { list, signature } = pageSections();
  pageSignature = signature;
  page = phoenix.ui.openPage({ title: "OpenSpeak", sections: list });
}

/** Ação feita na página: roda e reabre a página com o estado novo. */
function pageAction(fn) {
  return () => {
    fn();
    setTimeout(openPage, 900); // depois do estado novo do motor chegar
  };
}

/** As seções do painel só com o que a openPage antiga desenha: texto e botões. */
function pageSections() {
  /** @type {any[]} */
  const list = [];
  for (const s of /** @type {any[]} */ (sections())) {
    if (s.type === "text" || s.type === "code") {
      list.push({ type: "text", title: s.title, text: s.text });
    } else if (s.type === "notice") {
      list.push({ type: "text", title: `⚠ ${s.title}`, text: s.text });
    } else if (s.type === "select") {
      list.push({
        type: "buttons",
        title: s.title,
        buttons: s.options.map((o) => ({
          label: o.value === s.value ? `✓ ${o.label}` : o.label,
          onPress: pageAction(() => s.onChange(o.value)),
        })),
      });
    } else if (s.type === "switch") {
      list.push({
        type: "buttons",
        title: s.title,
        buttons: [{
          label: s.value ? "Ligado (tocar para desligar)" : "Desligado (tocar para ligar)",
          onPress: pageAction(() => s.onToggle(!s.value)),
        }],
      });
    } else if (s.type === "buttons") {
      list.push({
        type: "buttons",
        title: s.title,
        buttons: s.buttons.map((b) => ({ label: b.label, danger: b.danger, onPress: pageAction(b.onPress) })),
      });
    }
  }
  list.push({ type: "buttons", buttons: [{ label: "Atualizar", onPress: pageAction(() => send({ cmd: "state" })) }] });
  const signature = JSON.stringify(list.map((s) => [s.title, s.text, s.buttons?.map((b) => b.label)]));
  return { list, signature };
}

/** @returns {Phoenix.PageSection[]} */
function sections() {
  /** @type {Phoenix.PageSection[]} */
  const out = [];
  if (!phoenix.native) {
    out.push({
      type: "notice",
      title: "Falta permitir o código nativo",
      text: "Aceite o aviso do Sunbird sobre a biblioteca nativa do OpenSpeak (Configurações → Sunbird → OpenSpeak).",
      variant: "danger",
    });
    return out;
  }
  if (helperProblem) {
    out.push({ type: "notice", title: "Motor do OpenSpeak", text: `Não abriu: ${helperProblem}`, variant: "danger" });
    out.push({ type: "buttons", buttons: [{ label: "Tentar de novo", primary: true, onPress: () => retry() }] });
    return out;
  }
  if (lib === null) {
    out.push({ type: "text", text: "Carregando a biblioteca nativa…" });
    return out;
  }
  const { room, members } = currentRoom();
  if (!room) {
    out.push({
      type: "notice",
      title: "Fora de um canal de voz",
      text: "Entre num canal de voz para transmitir ou assistir. Se já estava num quando o plugin carregou, saia e entre de novo.",
    });
    return out;
  }
  const status = engine.connected
    ? `Conectado • ${members.length} ${members.length === 1 ? "pessoa" : "pessoas"} no canal`
    : engine.connecting
      ? "Conectando ao servidor…"
      : "Desconectado";
  out.push({ type: "text", title: "Canal de voz", text: status });
  if (engine.error) out.push({ type: "notice", title: "Servidor", text: engine.error, variant: "danger" });

  // Minha transmissão
  if (engine.live) {
    const names = engine.live.viewerNames ?? [];
    out.push({
      type: "text",
      title: "Você está transmitindo",
      text: `${engine.live.name} (${engine.live.quality})\n` +
        (names.length ? `Assistindo: ${names.join(", ")}` : "Ninguém assistindo ainda."),
    });
    out.push({
      type: "buttons",
      buttons: [{ label: "Parar transmissão", danger: true, onPress: () => send({ cmd: "stoplive" }) }],
    });
  } else {
    const options = [
      ...sources.screens.map((s) => ({ value: s.key, label: `Tela: ${s.label}` })),
      ...sources.windows.map((s) => ({ value: s.key, label: `Janela: ${s.label}` })),
    ];
    if (options.length) {
      out.push({
        type: "select",
        title: "O que transmitir",
        value: chosenSource || options[0].value,
        options,
        onChange: (value) => {
          chosenSource = value;
          phoenix.storage.set("source", value);
        },
      });
    } else {
      out.push({ type: "text", text: "Procurando telas e janelas…" });
    }
    out.push({
      type: "select",
      title: "Qualidade",
      value: quality,
      options: [
        { value: "720p30", label: "720p 30 fps" },
        { value: "1080p30", label: "1080p 30 fps" },
        { value: "1080p60", label: "1080p 60 fps" },
      ],
      onChange: (value) => {
        quality = value;
        phoenix.storage.set("quality", value);
      },
    });
    out.push({
      type: "switch",
      title: "Som do computador",
      description: "Sem o som do Discord.",
      value: audio,
      onToggle: (on) => {
        audio = on;
        phoenix.storage.set("audio", on);
        render();
      },
    });
    out.push({
      type: "buttons",
      align: "spread",
      buttons: [
        { label: "Atualizar lista", onPress: () => send({ cmd: "sources" }) },
        {
          label: "Transmitir",
          primary: true,
          onPress: () => {
            const source = chosenSource || options[0]?.value;
            if (!engine.connected) phoenix.ui.toast("OpenSpeak: ainda conectando ao servidor.");
            else if (!source) phoenix.ui.toast("OpenSpeak: nenhuma tela ou janela encontrada.");
            else send({ cmd: "golive", source, quality, audio });
          },
        },
      ],
    });
  }

  // Transmissões dos outros no canal
  const others = (engine.streams ?? []).filter((s) => !s.mine);
  if (!others.length) {
    out.push({ type: "text", title: "No canal", text: "Ninguém mais está transmitindo pelo OpenSpeak." });
  }
  for (const stream of others) {
    const watching = engine.watching === stream.id;
    const viewers = stream.viewers === 1 ? "1 assistindo" : `${stream.viewers} assistindo`;
    out.push({
      type: "buttons",
      title: `${stream.owner} — ${stream.name}`,
      buttons: [
        {
          label: watching ? "Parar de assistir" : `Assistir (${stream.quality}, ${viewers})`,
          primary: !watching,
          danger: watching,
          onPress: () => send(watching ? { cmd: "unwatch" } : { cmd: "watch", stream: stream.id }),
        },
      ],
    });
  }
  return out;
}

// ------------------------------------------------------------------ início

phoenix.onUnload(() => {
  alive = false;
  if (panel) panel.close();
  if (page) page.close();
  call("stop");
});

let loading = false;

/** Carrega a biblioteca nativa (uma vez) e abre o motor. */
async function boot() {
  if (loading || !phoenix.native) return render();
  loading = true;
  try {
    lib = await phoenix.native.load(DLL_URL, DLL_SHA256);
    startHelper();
  } catch (err) {
    lib = null;
    helperProblem = `biblioteca nativa: ${String(err)}`;
    render();
  } finally {
    loading = false;
  }
}

function retry() {
  if (lib === null) boot();
  else startHelper();
}

(async () => {
  try {
    const me = await phoenix.discord.me();
    if (me?.id) setMe(me);
  } catch (err) {
    phoenix.log.warn("OpenSpeak: sem o usuário atual ainda:", String(err));
  }
  await boot();
  await pollLoop();
})();
