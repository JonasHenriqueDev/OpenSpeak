#pragma once
// Constantes do protocolo OpenSpeak, compartilhadas por servidor e cliente.
// Os valores numéricos seguem os enums do cliente TeamSpeak 6
// (docs/ANALISE_TEAMSPEAK_P2P.md §3) e o cliente web (public/js/core/protocol.js).

#include <QString>
#include <QStringList>

namespace openspeak {

enum class StreamAccess : int { None = 0, Public = 1, ContactsOnly = 2, Private = 3 };
enum class StreamMode : int { None = 0, P2P = 1, SFU = 2 };
enum class StreamType : int { None = 0, Camera = 1, Screen = 2, Window = 3, ExistingSession = 4 };
enum class LeaveReason : int {
    None = 0, Left = 1, Denied = 2, Failed = 3, Kicked = 4, Banned = 5, StreamStopped = 6, ViewerLimit = 7,
};

namespace rc {
inline const QString Ok = QStringLiteral("ok");
inline const QString InvalidArgs = QStringLiteral("invalid_args");
inline const QString NotLoggedIn = QStringLiteral("not_logged_in");
inline const QString UnknownCommand = QStringLiteral("unknown_command");
inline const QString StreamNotFound = QStringLiteral("stream_not_found");
inline const QString ClientNotFound = QStringLiteral("client_not_found");
inline const QString ChannelNotFound = QStringLiteral("channel_not_found");
inline const QString PermissionDenied = QStringLiteral("permission_denied");
inline const QString NotInChannel = QStringLiteral("not_in_channel");
inline const QString ModeNotSupported = QStringLiteral("mode_not_supported");
inline const QString StreamLimit = QStringLiteral("stream_limit");
inline const QString ViewerLimit = QStringLiteral("viewer_limit");
inline const QString Banned = QStringLiteral("banned");
inline const QString AlreadyJoined = QStringLiteral("already_joined");
inline const QString NoPendingRequest = QStringLiteral("no_pending_request");
inline const QString PayloadTooLarge = QStringLiteral("payload_too_large");
inline const QString Internal = QStringLiteral("internal_error");
inline const QString SessionExpired = QStringLiteral("session_expired");
inline const QString AccessDenied = QStringLiteral("access_denied");
inline const QString ProfilePassword = QStringLiteral("profile_password");
inline const QString ProfileLocked = QStringLiteral("profile_locked");
inline const QString ProfileRequired = QStringLiteral("profile_required");
} // namespace rc

// Extensões anunciadas em capabilityExtensions (TS: STREAM_P2P / STREAM_SFU).
inline const QString CapStreamP2P = QStringLiteral("STREAM_P2P");
inline const QString CapStreamSFU = QStringLiteral("STREAM_SFU"); // só com relay de mídia (servidor nativo)
/// O relay aceita duas camadas de vídeo do transmissor (mid "video-low") e a
/// escolha de qualidade do espectador (`streamsignaling` {type:'layer'}).
inline const QString CapStreamSimulcast = QStringLiteral("STREAM_SFU_SIMULCAST");
/// Camada baixa sob demanda: quando nenhum espectador precisa dela, o relay manda ao
/// transmissor `streamsignaling` do clid 0 com {type:'lowlayer', active:false}; ele para
/// esse encoder e usa o bitrate dela na alta (Simulcast.h). {active:true} religa, com
/// keyframe. Transmissores antigos ignoram a mensagem e seguem mandando as duas.
inline const QString CapStreamLayerPause = QStringLiteral("STREAM_SFU_LAYER_PAUSE");
inline const QString CapProfiles = QStringLiteral("PROFILES");    // perfis guardados no servidor
inline const QString CapProfileMedia = QStringLiteral("PROFILE_MEDIA"); // banner baixado sob demanda
/// O servidor guarda os registros (logs) que o cliente manda com `clientlog`
/// {version, lines: [texto]}, para investigar bugs. Até ClientLogMaxLines por comando.
inline const QString CapClientLogs = QStringLiteral("CLIENT_LOGS");
constexpr int ClientLogMaxLines = 500;
/// Desenho na transmissão: espectadores mandam traços com `streamdraw` e o servidor
/// repassa (`notifystreamdraw`) aos outros espectadores; o transmissor nunca recebe.
/// {action:'stroke', stroke, color:'#rrggbb', width, points:[x,y,...], end} ou {action:'clear'}.
inline const QString CapStreamDraw = QStringLiteral("STREAM_DRAW");
constexpr int DrawMaxCoords = 512;   // x,y,x,y... por mensagem (256 pontos)
constexpr int DrawCoordMax = 10000;  // coordenadas normalizadas 0..10000 no quadro do vídeo
constexpr int DrawWidthMax = 40;     // espessura em milésimos da altura do vídeo
constexpr int DrawRatePerSec = 30;   // mensagens por segundo por cliente (balde com folga de 2 s)

/// Chat de texto único do servidor (só na memória). `chatsend` {text, image?: data URL,
/// imageWidth, imageHeight} → `notifychatmessage` {message} para todos; `chathistory`
/// devolve as últimas mensagens e `chatimage` {id} baixa a imagem de uma delas (as
/// mensagens só trazem image {type, width, height}). O autor edita (`chatedit` {id, text}) e
/// apaga (`chatdelete` {id}) as próprias; qualquer um fixa (`chatpin` {id, pinned}).
/// Mudanças vão a todos como `notifychatupdated` {message} e `notifychatdeleted` {id}.
inline const QString CapTextChat = QStringLiteral("TEXT_CHAT");
/// Salas do Discord (plugin do Sunbird): `login` com `room` (ex. "discord:<servidor>:<canal>")
/// põe o cliente numa sala isolada, uma por canal de voz. Ela tem um cid próprio (a partir de
/// RoomCidBase) que não aparece na lista de canais; quem está nela só vê e é visto por quem
/// está na mesma sala (clientes, streams, notificações), não usa o chat nem perfis e não muda
/// de canal. A sala some quando o último sai. Servidores sem a capacidade ignoram `room`:
/// o cliente confere a capacidade no login e desiste se ela faltar.
inline const QString CapDiscordRooms = QStringLiteral("DISCORD_ROOMS");
constexpr int RoomCidBase = 1'000'000;
constexpr int RoomKeyMax = 80;
constexpr int RoomsMax = 2000; // salas abertas ao mesmo tempo
constexpr int ChatTextMax = 2000;
constexpr int ChatHistoryMax = 200; // fora as fixadas, que nunca saem pelo teto
constexpr int ChatPinnedMax = 50;
constexpr int MaxChatImageBytes = 440 * 1024; // data URL; cabe numa mensagem do WebSocket
constexpr qint64 ChatImageStoreBytes = 32LL * 1024 * 1024; // passou disso, as imagens mais antigas expiram
constexpr int ChatBurst = 5;     // mensagens seguidas antes do limite
constexpr int ChatRatePerSec = 1; // depois, uma por segundo

/// Visual sorteado para quem entra sem perfil: o servidor escolhe na entrada e manda em
/// publicClient.guest {banner, ...}; a arte vem embutida no app (scripts/gen_guest_art.py),
/// então só o número viaja. Quem tem perfil nunca recebe `guest`.
constexpr int GuestBannerCount = 8;
constexpr int GuestAvatarCount = 12;

/// clid reservado do servidor como par WebRTC nos streams SFU (`streamsignaling`/`peerClid`).
constexpr int RelayClid = 0;

constexpr int MaxStreamsPerClient = 3;
constexpr int MaxThumbnailBytes = 256 * 1024;
constexpr int MaxSignalingBytes = 64 * 1024;
constexpr int MaxAvatarBytes = 64 * 1024;
// Banner e GIF da foto: cabem numa mensagem de sinalização junto com a capa da foto.
constexpr int MaxProfileMediaBytes = 440 * 1024;
/// Quanto uma sessão `resumable` espera a reconexão depois que a conexão cai.
constexpr int SessionGraceMs = 90'000;

} // namespace openspeak
