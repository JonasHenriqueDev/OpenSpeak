# CLAUDE.md

OpenSpeak: transmissão de vídeo (tela/janela/câmera com áudio) inspirada no motor de streaming e na UI do TeamSpeak 6. Docs, comentários, changelog e textos da UI em pt-BR. Análise do cliente TS: `docs/ANALISE_TEAMSPEAK_P2P.md`.

## Regras do projeto

- **Web congelada desde 2026-11-13** (commit `e8c73cc`, nativo 1.0.45): não mexer em `public/`, `server/`, `api/`, `vercel.json` nem `test/` (nada de features, espelhar protocolo ou correções), a não ser que o usuário peça aquela mudança específica. Features novas só em `native/` e `discord-bot/`.
- **Compatibilidade**: o servidor nativo ainda serve o `public/` congelado e clientes web antigos conectam nele. Mudança de protocolo no nativo entra atrás de uma capability nova; nunca remover nem mudar o sentido de comandos/campos que o web usa.
- **P2P desativado desde 1.0.36**: com relay toda transmissão é SFU (o servidor recusa `setupstream` P2P e não anuncia `STREAM_P2P`). P2P só sobra onde não há relay (tailnet da edição Full, servidor Node/Vercel). Melhorias de qualidade/banda miram `native/server/Sfu*` e o caminho cliente→SFU; não reintroduzir o seletor de modo.
- **Empacotar só a edição padrão** (`package.ps1` sem flags). `-Full`/`-Portable` só quando o usuário pedir no próprio pedido. Release só-padrão sobe `OpenSpeak-Setup-<versão>.exe`, `OpenSpeak-Setup.exe` e `SHA256SUMS-<versão>.txt`.
- Nunca chamar a edição padrão de "Lite" em UI, docs ou changelog (`lite` é só o id interno em `edition.txt`). A Full é "Completo"/"completa" na UI.
- Licença AGPL-3.0-or-later; atualizar `THIRD_PARTY_LICENSES.md` ao adicionar dependência.

## Estrutura

1. **Web + servidor Node** (congelados): `server/` (sinalização, `virtualServer.js`, `protocol.js`), `public/js/` (cliente WebRTC; celular/tablet usa `ui/MobileApp.js`, `?mobile=1` força), `api/` + `vercel.json` (Vercel: `/ws` → `api/ws.js`, sala em `server/cloudRoom.js` + `redisRoomStore.js`).
2. **App nativo Windows** (`native/`, C++ / Qt 6 QML / libdatachannel / FFmpeg+NVENC): cliente `OpenSpeak.exe` (`native/client/`), servidor `openspeak-server.exe` (`native/server/`, `VirtualServer.cpp`), protocolo em `native/common/Protocol.h`.
3. `discord-bot/` (bot Frisquila), `monitor/` (painel Python do servidor de produção).

Os dois clientes falam o mesmo protocolo. Nomes de comandos e classes copiam o TS6 de propósito (`setupstream`, `joinstreamrequest`, `respondjoinstreamrequest`, `streamsignaling`; `ScreenshareManager`, `StreamBase`, `SessionOutbound`/`SessionInbound`, `StatsCollector` com os mesmos limiares do TS). Fluxo: `setupstream` → `joinstreamrequest` (com codecs decodificáveis) → checagem de privacidade (Public/Contacts/Private) → `SessionOutbound` oferece → SDP/ICE por `streamsignaling` → mídia DTLS-SRTP.

## Capabilities do servidor nativo (onde olhar)

- `STREAM_SFU`: `native/server/Sfu*.cpp` (ingest, forwarder, egress, relay, fallback WebSocket `SfuWsViewer`).
- `STREAM_SFU_SIMULCAST`: segunda camada baixa (mid `video-low`, encoder próprio); o `Forwarder` troca de camada por espectador só em keyframe, reescrevendo seq/timestamp. Regra automática em `SfuLayerPolicy.h`; espectador escolhe com `streamsignaling` `{type:'layer', preference}` para clid 0.
- `STREAM_SFU_LAYER_PAUSE`: sem espectador na camada baixa por 30 s (`LowLayerControl`) o relay manda `{type:'lowlayer', active:false}`; o streamer pausa o encoder (aberto) e o bitrate vai para a alta (`common/Simulcast.h`, rampa ~4 s, só NVENC). `LayerPolicy::wantsLow` "aquece" abaixo de 80% para o keyframe chegar antes da troca em 60%.
- Encoder: tiers em `client/media/EncoderTuning.h`; `EncoderLoadGuard` cai de Quality para Fast se o encode passar de 70% do frame. Captura WGC (borda amarela) é só manual.
- `STREAM_DRAW`: `streamdraw` validado e limitado (30/s), repassado como `notifystreamdraw` só aos outros espectadores, nunca ao streamer; sem histórico. Cliente: `ScreenshareManager::drawTo/onDraw`, `qml/DrawingLayer.qml`, modo desenho em `StreamArea.qml` (`setDrawing`).
- `TEXT_CHAT` (só nativo): `server/ChatStore.*` (`OPENSPEAK_CHAT_DIR`, `off` = memória), 200 mensagens + até 50 fixadas; imagem nunca vai na mensagem (cliente busca com `chatimage`). Moderação do monitor via `OPENSPEAK_CHAT_MODERATION_FILE` (`VirtualServer::applyChatModeration`). Cliente: `core/ChatModel.*`, `qml/ChatPanel.qml`.
- Visual de convidado: `publicClient.guest` {banner, avatar, color} só com índices; arte original gerada por `scripts/gen_guest_art.py` em `native/client/assets/guest/`; contagens em `Protocol.h`.
- Funções ligáveis pelo monitor: `OPENSPEAK_FEATURES_FILE` (`{"textChat","guestLook"}`), relido a cada 2 s; `VirtualServer::setFeatures` avisa os clientes na hora.
- `PROFILES` / `PROFILE_MEDIA`: senha via `setprofilepassword`; mídia pesada fora do `publicClient` (só `mediaTag`, busca com `profilemedia`). JSON compartilhado por `server/profileStore.js` e `native/server/ProfileStore.cpp` (`OPENSPEAK_PROFILES_FILE`).
- `CLIENT_LOGS`: `native/server/LogStore.*` (`OPENSPEAK_LOG_DIR`); cliente `core/ClientLog.*` (setting `sendLogs`).
- `DISCORD_ROOMS`: sala isolada por canal de voz (`room` = `discord:<guild>:<channel>`), ainda sem uso.
- Keep awake: `ScreenshareManager::updateKeepAwake` + `core/KeepAwake.*` seguram a energia enquanto houver stream assistido.

## Comandos

```bash
npm start / npm test                    # web/Node (congelado); node --test test/server.test.js
powershell -ExecutionPolicy Bypass -File native/build.ps1               # build Release + só os testes cujas entradas mudaram
powershell -ExecutionPolicy Bypass -File native/build.ps1 -AllTests     # suíte completa
powershell -ExecutionPolicy Bypass -File native/build.ps1 -DryRun       # mostra a seleção de testes
powershell -ExecutionPolicy Bypass -File native/build.ps1 -ServerOnly
powershell -ExecutionPolicy Bypass -File native/build.ps1 -Tests 'tst_engine|ui_'   # força testes (regex do ctest)
powershell -ExecutionPolicy Bypass -File native/package.ps1             # instalador da edição padrão em native/dist
ctest --test-dir native/build -C Release -R tst_virtualserver --output-on-failure   # um teste (Qt bin no PATH)
```

Toolchain fixa nos scripts: VS 2026, Qt `C:\Qt\6.11.3\msvc2022_64`, vcpkg `D:\Dev\vcpkg`, triplet `x64-windows-static-md`, deps em `native/vcpkg_installed` (em worktree, apontar para as do checkout principal). Seleção de testes em `native/tests/TestSelection.ps1`: cada teste lista seus arquivos de entrada; **teste ou arquivo novo precisa entrar no mapa** (o que não está mapeado faz rodar tudo).

## Versão, releases e edições

- Versão só em `native/VERSION` → CMake `OPENSPEAK_RELEASE_VERSION` → `build/generated/Version.cpp` (`common/Version.cpp.in`). Nunca reintroduzir uma compile definition de versão.
- Release: escrever o topo do `native/CHANGELOG.md` (`# OpenSpeak <versão> — <resumo>`, vira título e notas) e rodar `native/release.ps1 <versão>` (`-DryRun`, `-Yes`; sufixo `-x` = pré-release). Exige `main` limpa e em dia; empacota, confere o SHA256SUMS, commita `chore(native): versão X (resumo)`, cria a tag e a release no GitHub.
- Edições compartilham o `OpenSpeak.exe`; `edition.txt` escolhe. Padrão (`OpenSpeak-Setup.exe`): só cliente de servidor. Full (`OpenSpeak-Full-Setup.exe`): + Tailnet, sala web e servidor dedicado. Atualização: `core/AutoUpdater.*`, `UpdatePolicy.*`, `docs/ATUALIZACOES.md`. Instalador: `native/installer/OpenSpeak.iss`.

## Produção

- Servidor padrão `wss://openspeak.duckdns.org/ws`: servidor nativo numa VM Oracle atrás do Caddy.
- `monitor/` (Python só stdlib, testes em `monitor/test_monitor.py`) lê o snapshot de `OPENSPEAK_METRICS_FILE`; escuta só em `127.0.0.1:9990` e não pode ser exposto. Campos do snapshot (IPs, User-Agent…) nunca vão para a lista pública de salas nem para `/api/live`.

## Bot do Discord (Frisquila)

`discord-bot/` é um projeto Node à parte (`npm test` lá dentro). Lê `GET /api/live` (e recebe webhook `OPENSPEAK_LIVE_WEBHOOK`) para anunciar lives; painel `/painel` (`src/panel.js`, customIds `os:*`), `/links` por usuário; corrige links de X/TikTok/Instagram (`src/xlinks.js`); comandos de Deadlock (`src/deadlock.js`, `dlview.js`, `buildcode.js`, `buildimage.js`); perguntas livres `@Frisquila` em `src/ask.js` via ia-gateway (repo JonasHenriqueDev/ia-gateway); cache em `src/answercache.js`; respostas sobre o OpenSpeak e issues no GitHub em `src/openspeak.js`.

- **Manter `OPENSPEAK_FACTS` (`src/openspeak.js`) atualizado** quando features do app mudarem.
- `/api/live` só expõe campos públicos.
- Nunca importar `src/bot.js` localmente (`node -e "import('./src/bot.js')"`): ele conecta no Discord ao carregar e responde em dobro com a VM.

Plugin do Discord (Sunbird): `native/discord/`, no branch `discord-sunbird` (ainda fora da main); detalhes em `native/discord/README.md`.

## Revisão e testes

Ao terminar uma funcionalidade completa, chame o subagente testador e depois o revisor (não para mudanças pequenas: texto, estilo, renomear, configuração). Corrija o que apontarem e rode só o testador de novo. Se o usuário disser "sem revisão", pule os dois. O revisor não tem Bash: passe o `git diff` na mensagem. Se um subagente acabar os turnos sem relatório, peça a entrega com SendMessage ou confira build/testes você mesmo.
