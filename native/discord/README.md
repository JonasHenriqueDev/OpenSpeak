# OpenSpeak no Discord (plugin do Sunbird)

Transmissão de tela ou janela do OpenSpeak dentro do Discord Phoenix, pelo
[Sunbird](https://github.com/sunbird-tools/sunbird).

## Peças

| Peça | O que faz |
|---|---|
| `plugin/openspeak.js` | Plugin JS do Sunbird: botão **Transmitir** ao lado do Mutar, que manda `panel` ao motor e abre a janela do OpenSpeak; leitura do canal de voz atual e de quem está nele (eventos do gateway + o próprio op 4). Sem o motor, um painel do Sunbird (flutuante a partir da versão depois da 0.8.4; antes, uma página só com texto e botões) mostra o problema e as mesmas opções. |
| `sunbird/OpenSpeakSunbird.cpp` | `openspeak_sunbird.dll`, carregada pela permissão `native` do Sunbird dentro do Discord. Só Win32 e CRT estático: abre o motor como processo à parte (job que morre com o Discord) e repassa linhas JSON (`start`, `send`, `poll`, `stop`). Avisa o motor da janela do Discord. |
| `helper/` | `openspeak-discord.exe`: o motor do OpenSpeak (`openspeak_engine`: captura, NVENC, WebRTC H.264, SFU) sem a interface Qt do app, e o player. Protocolo em `DiscordBridge.h`. |
| `helper/Panel.qml` | Painel: janela sem borda "possuída" pela do Discord (`PanelController`), no centro dele, com a cara do app (tema Meia-noite): abas Telas/Janelas com prévia (`SourceThumbnails` e prévia ao vivo da escolhida), qualidade, som do computador, Transmitir/Parar com a própria transmissão ao vivo, e as transmissões do canal com Assistir. Esc ou ✕ fecha. |
| `helper/Player.qml` | Player: janela sem borda "possuída" pela janela do Discord (fica por cima dele e some quando ele minimiza), posição em frações da área do Discord. Arrastar move, canto redimensiona, duplo clique preenche, volume igual ao do app (`VolumeSlider.qml`, trava em 100%, até 500%). |
| servidor | `DISCORD_ROOMS` no `VirtualServer`: `login` com `room` põe o cliente numa sala isolada, uma por canal de voz (`discord:<servidor>:<canal>`). |

Cada transmissão é privada: o motor de quem transmite aceita só quem está no
canal de voz (lista mandada pelo plugin; quem acabou de entrar tem 10 s para
aparecer nela). O Go Live do Discord não é substituído.

## Instalar

```powershell
powershell -ExecutionPolicy Bypass -File native/build.ps1
powershell -ExecutionPolicy Bypass -File native/discord/install.ps1
```

O instalador copia o motor para `%LOCALAPPDATA%\OpenSpeak-Discord`, põe a DLL em
`<sunbird>\native\<sha256>.dll` (o Sunbird usa a cópia local e não baixa da
URL) e o plugin com esse hash em `<sunbird>\plugins\openspeak.js`. Depois,
reinicie o Discord pelo Sunbird e aceite o aviso do código nativo.

O servidor configurado no plugin precisa ter `DISCORD_ROOMS` (servidor nativo
deste branch); sem isso o painel mostra o erro e nada entra na sala normal.

## Limitações conhecidas

- Plugin recarregado com você já num canal: saia e entre de novo para ele
  saber o canal (o Phoenix não guarda estados de voz no cache).
- Sem autenticação do Discord: a chave da sala (ids do servidor e do canal) e
  o uid (`discord:<id>`) vêm do cliente e não são verificados. A sala é isolada
  da normal e das outras, e quem transmite só aceita uids que estão no canal,
  mas alguém que saiba os ids e se passe por um membro consegue assistir. Para
  fechar isso falta provar a identidade (OAuth do Discord no servidor, que já
  tem `DiscordAuth`).
