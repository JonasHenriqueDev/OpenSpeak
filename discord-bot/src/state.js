// Estado do bot em disco (state.json): mensagens publicadas e as escolhas do /painel e do /links.
import fs from 'node:fs';

const object = value => (value && typeof value === 'object' ? value : {});

/** Lê o estado. Arquivo ilegível é guardado de lado, para o próximo salvamento não apagar as escolhas. */
export function readState(file, log = () => {}) {
  let state = {};
  try {
    state = object(JSON.parse(fs.readFileSync(file, 'utf8')));
  } catch (err) {
    if (err.code !== 'ENOENT') {
      const aside = `${file}.ilegivel-${Date.now()}`;
      try {
        fs.renameSync(file, aside);
        log('aviso: estado ilegível guardado em', aside, err.message);
      } catch (moveErr) {
        // Sem conseguir ler nem guardar: melhor parar do que gravar vazio por cima.
        throw new Error(`não foi possível ler ${file} (${err.message}) nem guardá-lo (${moveErr.message})`);
      }
    }
  }
  return {
    messages: object(state.messages),
    voice: object(state.voice), // canal -> status escrito
    settings: object(state.settings), // escolhas do /painel
    // Por servidor do Discord: { chat, voiceStatus, links } (escolhas do /painel naquele servidor).
    guilds: object(state.guilds),
    links: state.links, // formato antigo (só migração)
    // Por usuário do Discord: { links: true/false } (escolha do /links; vale em todos os servidores).
    users: object(state.users),
    // Rede -> desde quando nenhum serviço de prévia funciona (já avisado).
    linksDown: object(state.linksDown),
  };
}

/** Grava num temporário e troca: uma queda no meio não corta o arquivo. */
export function writeState(file, state, log = () => {}) {
  const tmp = `${file}.tmp`;
  try {
    fs.writeFileSync(tmp, JSON.stringify(state, null, 2));
    fs.renameSync(tmp, file);
  } catch (err) {
    log('aviso: não foi possível salvar o estado:', err.message);
  }
}
