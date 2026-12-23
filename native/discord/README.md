# OpenSpeak no Discord (plugin do Sunbird)

Transmissão de tela ou janela do OpenSpeak dentro do Discord Phoenix, pelo
[Sunbird](https://github.com/sunbird-tools/sunbird).

## Peças

| Peça | O que faz |
|---|---|
| `plugin/openspeak.js` | Plugin JS do Sunbird: botão **Transmitir** ao lado do Mutar, que manda `panel` ao motor e abre a janela do OpenSpeak; leitura do canal de voz atual e de quem está nele (eventos do gateway + o próprio op 4). Sem o motor, um painel do Sunbird (flutuante a partir da versão depois da 0.8.4; antes, uma página só com texto e botões) mostra o problema e as mesmas opções. |
| `sunbird/OpenSpeakSunbird.cpp` | `openspeak_sunbird.dll`, carregada pela permissão `native` do Sunbird dentro do Discord. Só Win32 e CRT estático: abre o motor como processo à parte (job que morre com o Discord) e repassa linhas JSON (`start`, `send`, `poll`, `stop`). Avisa o motor da janela do Discord. |
| `helper/` | `openspeak-discord.exe`: o motor do OpenSpeak (`openspeak_engine`: captura, NVENC, WebRTC H.264, SFU) sem a interface Qt do app, e o player. Protocolo em `DiscordBridge.h`. |
| `helper/Panel.qml` | Painel em modal: janela transparente "possuída" pela do Discord (`PanelController`) cobrindo a área dele, fundo escurecido e cartão no visual do Discord (cores, gg sans quando instalada, desenhado do zero): abas Aplicativos/Telas com miniaturas (`SourceThumbnails`, prévia ao vivo da escolhida), resolução, fps e som no rodapé, Transmitir/Parar com a própria transmissão ao vivo, e a aba Assistir com as transmissões do servidor. |
| `helper/Player.qml` | Player: janela sem borda "possuída" pela janela do Discord (fica por cima dele e some quando ele minimiza), posição em frações da área do Discord. Arrastar move, canto redimensiona, duplo clique preenche, volume igual ao do app (`VolumeSlider.qml`, trava em 100%, até 500%). |
| servidor | `DISCORD_ROOMS` no `VirtualServer`: `login` com `room` põe o cliente numa sala isolada, uma por canal de voz (`discord:<servidor>:<canal>`). O motor não usa mais isso (veja abaixo); fica para uso futuro. |

As transmissões são globais: o motor entra na sala principal do servidor, como o
app, com o uid `discord:<id>` e o nome do Discord, e transmite em público. Quem
transmite pelo Discord aparece no app OpenSpeak e em qualquer canal de voz do
Discord, e as transmissões do app aparecem no painel do plugin. O canal de voz
atual só separa, na aba Assistir, "No seu canal de voz" das outras. O Go Live
do Discord não é substituído (o Sunbird não deixa mexer no botão dele).

O painel é um modal: cobre a área do Discord com o fundo escurecido, abre quando
o botão do mouse é solto (o Sunbird chama o `onPress` ao apertar) e fecha no
fundo, no Esc, no ✕ ou em Cancelar, devolvendo o foco ao Discord.

## Instalar

```powershell
powershell -ExecutionPolicy Bypass -File native/build.ps1
powershell -ExecutionPolicy Bypass -File native/discord/install.ps1
```

O instalador copia o motor para `%LOCALAPPDATA%\OpenSpeak-Discord`, põe a DLL em
`<sunbird>\native\<sha256>.dll` (o Sunbird usa a cópia local e não baixa da
URL) e o plugin com esse hash em `<sunbird>\plugins\openspeak.js`. Depois,
reinicie o Discord pelo Sunbird e aceite o aviso do código nativo.

Qualquer servidor nativo do OpenSpeak serve (o motor entra como um cliente comum).

## Limitações conhecidas

- Plugin recarregado com você já num canal: saia e entre de novo para ele
  saber o canal (o Phoenix não guarda estados de voz no cache).
- Sem autenticação do Discord: o uid (`discord:<id>`) e o nome vêm do cliente e
  não são verificados, então alguém pode se passar por outra pessoa do Discord.
  Para fechar isso falta provar a identidade (OAuth do Discord no servidor, que
  já tem `DiscordAuth`).
- Transmissão pública: qualquer um conectado ao servidor do OpenSpeak assiste.
