// Painel do OpenSpeak dentro do Discord, como um modal dele: a janela cobre a área do
// Discord (PanelController), o fundo escurece e o cartão fica no centro, com as cores, a
// fonte e a disposição do seletor de compartilhar tela do Discord (desenhado do zero):
// abas Aplicativos/Telas com miniaturas e o nome embaixo, resolução e fps, e Transmitir
// no rodapé. A aba Assistir lista as transmissões do servidor (do app e do Discord),
// separando as de quem está no seu canal de voz. Clicar no fundo, Esc ou ✕ fecha.
import QtQuick
import QtQuick.Controls
import QtMultimedia

Item {
    id: root
    focus: true
    Keys.onEscapePressed: panel.hidePanel()

    // Cores do tema escuro do Discord.
    QtObject {
        id: dc
        readonly property color modal: "#313338"
        readonly property color secondary: "#2b2d31"
        readonly property color tertiary: "#1e1f22"
        readonly property color hover: "#393c41"
        readonly property color header: "#f2f3f5"
        readonly property color text: "#dbdee1"
        readonly property color muted: "#949ba4"
        readonly property color faint: "#6d6f78"
        readonly property color blurple: "#5865f2"
        readonly property color blurpleHover: "#4752c4"
        readonly property color grey: "#4e5058"
        readonly property color greyHover: "#6d6f78"
        readonly property color red: "#da373c"
        readonly property color redHover: "#a12828"
        readonly property color green: "#23a55a"
        readonly property string font: Qt.fontFamilies().indexOf("gg sans") >= 0 ? "gg sans" : "Segoe UI"
    }

    readonly property var st: bridge.state
    readonly property bool connected: !!st.connected
    readonly property var live: st.live || null
    readonly property bool isLive: !!st.live
    // Só trocam quando mudam de fato: o estado chega a cada pouco e recriar as linhas
    // perderia um clique em Assistir no meio.
    property var others: []
    property var inChannel: []
    property var elsewhere: []
    function updateStreams() {
        const list = (st.streams || []).filter(s => !s.mine)
        if (JSON.stringify(list) === JSON.stringify(others)) return
        others = list
        inChannel = list.filter(s => s.inMyChannel)
        elsewhere = list.filter(s => !s.inMyChannel)
    }
    onStChanged: {
        updateStreams()
        if (pendingWatch && st.watching === pendingWatch) { pendingWatch = ""; panel.hidePanel() }
    }
    // Assistir: o painel fecha quando a transmissão começa a abrir no player.
    property string pendingWatch: ""
    onPendingWatchChanged: if (pendingWatch) watchTimeout.restart()
    Timer { id: watchTimeout; interval: 5000; onTriggered: root.pendingWatch = "" } // a transmissão sumiu
    property int tab: 1 // 0 aplicativos (janelas), 1 telas, 2 assistir
    property var sourceList: []
    property var selected: null
    property var thumbnails: ({})
    // Entre o Transmitir e o servidor aceitar: a grade fica travada.
    property bool starting: false

    readonly property string resolution: bridge.quality.indexOf("1080") === 0 ? "1080p" : "720p"
    readonly property int fps: bridge.quality.endsWith("60") ? 60 : 30
    function setQuality(res, f) { bridge.quality = res + f }

    function key(s) { return s.id + ":" + s.type }
    function refreshSources() {
        SourceThumbnails.stop()
        if (Screenshare.previewActive) Screenshare.closePreview()
        selected = null
        thumbnails = ({})
        sourceList = tab === 2 ? [] : bridge.sources(tab === 0 ? 3 : 2)
        SourceThumbnails.start(sourceList)
    }
    function switchTab(t) {
        if (tab === t) return
        tab = t
        if (!isLive) refreshSources()
    }
    function pick(s) { selected = Screenshare.openPreview(s, fps) ? s : null }
    function goLive() {
        if (!selected || starting) return
        starting = true
        startingTimeout.restart()
        bridge.goLiveWith(selected)
    }
    // O servidor não respondeu: destrava, a não ser que a captura já esteja indo ao ar.
    Timer { id: startingTimeout; interval: 20000; onTriggered: if (!Screenshare.streaming) root.starting = false }

    Connections {
        target: bridge
        // Erro no caminho (sem conexão, captura falhou): destrava e mostra.
        function onNoticeChanged() {
            if (bridge.notice !== "") { root.starting = false; noticeTimer.restart() }
        }
    }
    Connections {
        target: panel
        function onShownChanged() {
            if (panel.shown) {
                bridge.clearNotice()
                if (!root.isLive) root.refreshSources()
            } else {
                SourceThumbnails.stop()
                if (Screenshare.previewActive) Screenshare.closePreview()
                root.selected = null
            }
        }
    }
    Connections {
        target: SourceThumbnails
        function onReady(key, image) { root.thumbnails = Object.assign({}, root.thumbnails, { [key]: image }) }
    }
    Connections {
        target: Screenshare
        function onPreviewChanged() { if (!Screenshare.previewActive) root.selected = null }
    }
    onIsLiveChanged: {
        starting = false
        if (isLive) SourceThumbnails.stop() // as miniaturas não disputam com a captura ao vivo
        else if (panel.shown) refreshSources()
    }
    Component.onCompleted: { updateStreams(); if (panel.shown) refreshSources() }

    // Ícones de traço desenhados aqui (SVG próprio).
    component Glyph: Image {
        property string name
        property color tint: dc.text
        property int size: 18
        readonly property var paths: ({
            screen: '<rect x="2" y="4" width="20" height="13" rx="2"/><path d="M8 21h8M12 17v4"/>',
            window: '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 9h18"/>',
            close: '<path d="M6 6l12 12M18 6L6 18"/>',
            warning: '<path d="M12 3l10 18H2z"/><path d="M12 10v5M12 18v.5"/>',
            refresh: '<path d="M20 11a8 8 0 1 0-2.3 5.7M20 4v7h-7"/>'
        })
        width: size; height: size
        sourceSize: Qt.size(size * 2, size * 2)
        smooth: true
        source: {
            const body = paths[name]
            if (!body) return ""
            const c = tint.toString()
            return "data:image/svg+xml;utf8," + encodeURIComponent(
                '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="' + c
                + '" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">' + body + '</svg>')
        }
    }

    // Botão como os do Discord: azul (principal), cinza (secundário), vermelho ou só texto.
    component DcButton: Rectangle {
        id: btn
        property string text
        property string kind: "grey" // blurple, grey, red, link
        property bool active: true
        signal clicked()
        implicitWidth: Math.max(96, label.implicitWidth + 32)
        implicitHeight: 38
        radius: 3
        opacity: active ? 1 : 0.5
        color: kind === "link" ? "transparent"
             : kind === "blurple" ? (mouse.containsMouse && active ? dc.blurpleHover : dc.blurple)
             : kind === "red" ? (mouse.containsMouse && active ? dc.redHover : dc.red)
             : (mouse.containsMouse && active ? dc.greyHover : dc.grey)
        Text {
            id: label
            anchors.centerIn: parent
            text: btn.text
            color: btn.kind === "link" ? dc.header : "white"
            font.family: dc.font
            font.pixelSize: 14
            font.weight: Font.Medium
            font.underline: btn.kind === "link" && mouse.containsMouse
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: btn.active ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: if (btn.active) btn.clicked()
        }
    }

    // Opção em pílula (resolução e fps).
    component Pill: Rectangle {
        id: pill
        property string text
        property bool on: false
        signal clicked()
        implicitWidth: pillText.implicitWidth + 24
        implicitHeight: 32
        radius: 16
        color: on ? dc.blurple : pillMouse.containsMouse ? dc.hover : dc.tertiary
        Text { id: pillText; anchors.centerIn: parent; text: pill.text; color: pill.on ? "white" : dc.text; font.family: dc.font; font.pixelSize: 13; font.weight: Font.Medium }
        MouseArea { id: pillMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: pill.clicked() }
    }

    component Caption: Text {
        color: dc.muted
        font.family: dc.font
        font.pixelSize: 12
        font.weight: Font.Bold
        font.letterSpacing: 0.2
    }

    // Fundo escurecido do modal: clicar fora do cartão fecha.
    Rectangle {
        anchors.fill: parent
        color: "#000000"
        opacity: panel.shown ? 0.7 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        MouseArea { anchors.fill: parent; onClicked: panel.hidePanel() }
    }

    // Sombra do cartão, em camadas.
    Repeater {
        model: 6
        Rectangle {
            required property int index
            anchors.centerIn: card
            width: card.width + (index + 1) * 6
            height: card.height + (index + 1) * 6
            radius: 8 + (index + 1) * 3
            color: "transparent"
            border.width: 3
            border.color: Qt.rgba(0, 0, 0, 0.12 - index * 0.018)
            scale: card.scale
            opacity: card.opacity
        }
    }

    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(860, parent.width - 48)
        height: Math.min(640, parent.height - 48)
        radius: 8
        color: dc.modal
        clip: true
        // Abre como os modais do Discord: cresce um pouco e aparece.
        scale: panel.shown ? 1 : 0.94
        opacity: panel.shown ? 1 : 0
        Behavior on scale { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
        Behavior on opacity { NumberAnimation { duration: 120 } }
        // Cliques no cartão não chegam ao fundo.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }

        // ------------------------------------------------------------ cabeçalho
        Item {
            id: header
            anchors { left: parent.left; right: parent.right; top: parent.top }
            height: 64
            Text {
                anchors { left: parent.left; leftMargin: 16; top: parent.top; topMargin: 16 }
                text: root.isLive ? "Você está transmitindo" : "Transmitir com o OpenSpeak"
                color: dc.header
                font.family: dc.font
                font.pixelSize: 20
                font.weight: Font.DemiBold
            }
            Text {
                anchors { left: parent.left; leftMargin: 16; bottom: parent.bottom; bottomMargin: 4 }
                color: dc.muted
                font.family: dc.font
                font.pixelSize: 12
                text: !root.connected ? (root.st.connecting ? "Conectando ao OpenSpeak…" : (root.st.error || "Desconectado do OpenSpeak"))
                    : root.st.watching ? "Você está assistindo uma transmissão (na janela flutuante). Para parar, use o ✕ dela ou a aba Assistir."
                    : "Todos no servidor do OpenSpeak, no app ou no Discord, podem assistir."
            }
            Item {
                anchors { right: parent.right; rightMargin: 12; top: parent.top; topMargin: 12 }
                width: 28; height: 28
                Glyph { anchors.centerIn: parent; name: "close"; tint: closeMouse.containsMouse ? dc.header : dc.muted; size: 20 }
                MouseArea { id: closeMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: panel.hidePanel() }
            }
        }

        // ------------------------------------------------------------ abas
        Row {
            id: tabs
            anchors { left: parent.left; leftMargin: 16; top: header.bottom; topMargin: 12 }
            spacing: 24
            Repeater {
                model: root.isLive ? [{ label: "Sua transmissão", t: -1 }, { label: "Assistir", t: 2 }]
                                   : [{ label: "Aplicativos", t: 0 }, { label: "Telas", t: 1 }, { label: "Assistir", t: 2 }]
                delegate: Item {
                    id: tabItem
                    required property var modelData
                    readonly property bool on: modelData.t === -1 ? root.tab !== 2 : root.tab === modelData.t
                    width: tabText.implicitWidth + (badge.visible ? badge.width + 6 : 0)
                    height: 30
                    Text {
                        id: tabText
                        text: tabItem.modelData.label
                        color: tabItem.on ? dc.header : tabMouse.containsMouse ? dc.text : dc.muted
                        font.family: dc.font
                        font.pixelSize: 16
                        font.weight: Font.Medium
                    }
                    Rectangle {
                        id: badge
                        visible: tabItem.modelData.t === 2 && root.others.length > 0
                        anchors { left: tabText.right; leftMargin: 6; verticalCenter: tabText.verticalCenter }
                        width: Math.max(18, badgeText.implicitWidth + 10); height: 18; radius: 9
                        color: dc.red
                        Text { id: badgeText; anchors.centerIn: parent; text: root.others.length; color: "white"; font.family: dc.font; font.pixelSize: 11; font.bold: true }
                    }
                    Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 2; radius: 1; color: dc.blurple; visible: tabItem.on }
                    MouseArea {
                        id: tabMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.switchTab(tabItem.modelData.t === -1 ? 1 : tabItem.modelData.t)
                    }
                }
            }
        }
        Rectangle {
            visible: !root.isLive && root.tab !== 2
            anchors { right: parent.right; rightMargin: 16; verticalCenter: tabs.verticalCenter }
            width: 28; height: 28; radius: 4
            color: refreshMouse.containsMouse ? dc.hover : "transparent"
            Glyph { anchors.centerIn: parent; name: "refresh"; tint: dc.muted; size: 16 }
            MouseArea { id: refreshMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.refreshSources() }
            ToolTip.visible: refreshMouse.containsMouse
            ToolTip.text: "Atualizar a lista"
        }
        Rectangle { id: tabLine; anchors { left: parent.left; right: parent.right; top: tabs.bottom; topMargin: 2 } height: 1; color: dc.tertiary }

        // ------------------------------------------------------------ aviso de erro
        Rectangle {
            id: noticeBar
            visible: bridge.notice !== ""
            anchors { left: parent.left; right: parent.right; top: tabLine.bottom; margins: 16 }
            height: visible ? noticeText.implicitHeight + 16 : 0
            radius: 4
            color: Qt.rgba(0.855, 0.216, 0.235, 0.16)
            border.color: dc.red
            Row {
                anchors { left: parent.left; leftMargin: 10; right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                spacing: 8
                Glyph { name: "warning"; tint: dc.red; size: 15 }
                Text { id: noticeText; width: parent.width - 30; text: bridge.notice; color: dc.text; font.family: dc.font; font.pixelSize: 13; wrapMode: Text.Wrap }
            }
            Timer { id: noticeTimer; interval: 8000; onTriggered: bridge.clearNotice() }
        }

        // ------------------------------------------------------------ conteúdo
        Item {
            id: body
            anchors { left: parent.left; right: parent.right; top: noticeBar.visible ? noticeBar.bottom : tabLine.bottom; bottom: footer.top; margins: 16 }

            // Telas e aplicativos com miniatura
            GridView {
                id: grid
                anchors.fill: parent
                visible: !root.isLive && root.tab !== 2
                clip: true
                cellWidth: width / Math.max(2, Math.floor(width / 250))
                cellHeight: cellWidth * 9 / 16 + 40
                model: root.sourceList
                ScrollBar.vertical: ScrollBar {}
                delegate: Item {
                    id: tile
                    required property var modelData
                    readonly property string key: root.key(modelData)
                    readonly property bool isSelected: !!root.selected && root.key(root.selected) === key
                    width: grid.cellWidth
                    height: grid.cellHeight
                    Rectangle {
                        id: shot
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 6 }
                        height: width * 9 / 16
                        radius: 8
                        color: dc.tertiary
                        border.width: tile.isSelected ? 3 : tileMouse.containsMouse ? 2 : 0
                        border.color: tile.isSelected ? dc.blurple : dc.greyHover
                        Item {
                            anchors.fill: parent
                            anchors.margins: tile.isSelected ? 3 : 0
                            clip: true
                            Image {
                                anchors.fill: parent
                                source: root.thumbnails[tile.key] || ""
                                fillMode: Image.PreserveAspectCrop
                                visible: !tile.isSelected
                            }
                            VideoOutput {
                                id: tileVideo
                                anchors.fill: parent
                                visible: tile.isSelected
                                fillMode: VideoOutput.PreserveAspectFit
                            }
                        }
                        Column {
                            anchors.centerIn: parent
                            spacing: 8
                            visible: !tile.isSelected && !root.thumbnails[tile.key]
                            Glyph { anchors.horizontalCenter: parent.horizontalCenter; name: root.tab === 0 ? "window" : "screen"; tint: dc.faint; size: 28 }
                            Text {
                                text: root.thumbnails[tile.key] === undefined ? "Carregando prévia…" : "Prévia indisponível"
                                font.family: dc.font; font.pixelSize: 12; color: dc.faint
                            }
                        }
                    }
                    Text {
                        anchors { left: parent.left; right: parent.right; top: shot.bottom; topMargin: 6; leftMargin: 8; rightMargin: 8 }
                        horizontalAlignment: Text.AlignHCenter
                        text: tile.modelData.label
                        elide: Text.ElideRight
                        font.family: dc.font
                        font.pixelSize: 14
                        font.weight: tile.isSelected ? Font.DemiBold : Font.Normal
                        color: tile.isSelected ? dc.header : dc.text
                    }
                    MouseArea {
                        id: tileMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: !root.starting
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.pick(tile.modelData)
                        onDoubleClicked: { root.pick(tile.modelData); root.goLive() }
                    }
                    ToolTip.visible: tileMouse.containsMouse
                    ToolTip.text: tile.modelData.label
                    onIsSelectedChanged: {
                        if (isSelected) Screenshare.attachPreview(tileVideo.videoSink)
                        else Screenshare.detachPreview(tileVideo.videoSink)
                    }
                    Component.onCompleted: if (isSelected) Screenshare.attachPreview(tileVideo.videoSink)
                    Component.onDestruction: Screenshare.detachPreview(tileVideo.videoSink)
                }
                Text {
                    anchors.centerIn: parent
                    visible: grid.count === 0
                    text: root.tab === 0 ? "Nenhum aplicativo aberto para compartilhar." : "Nenhuma tela encontrada."
                    font.family: dc.font
                    color: dc.muted
                }
            }

            // Ao vivo: a própria transmissão
            Column {
                anchors.fill: parent
                visible: root.isLive && root.tab !== 2
                spacing: 12
                Rectangle {
                    width: parent.width
                    height: Math.min(parent.height - liveInfo.implicitHeight - 12, width * 9 / 16)
                    radius: 8
                    color: dc.tertiary
                    clip: true
                    VideoOutput {
                        id: ownVideo
                        anchors.fill: parent
                        fillMode: VideoOutput.PreserveAspectFit
                        property string attached: ""
                        function sync() {
                            const id = root.live && panel.shown ? root.live.id : ""
                            if (id === attached) return
                            if (attached) Screenshare.detachOwnPreview(attached, videoSink)
                            attached = id
                            if (id) Screenshare.attachOwnPreview(id, videoSink)
                        }
                        Connections { target: root; function onLiveChanged() { ownVideo.sync() } }
                        // A transmissão só existe no motor depois do aceite do servidor: tenta de novo.
                        Connections { target: Screenshare; function onItemsChanged() { if (ownVideo.attached) Screenshare.attachOwnPreview(ownVideo.attached, ownVideo.videoSink) } }
                        Connections { target: panel; function onShownChanged() { ownVideo.sync() } }
                        Component.onCompleted: sync()
                        Component.onDestruction: if (attached) Screenshare.detachOwnPreview(attached, videoSink)
                    }
                    Rectangle {
                        anchors { left: parent.left; top: parent.top; margins: 10 }
                        width: liveTag.implicitWidth + 12; height: 20; radius: 4
                        color: dc.red
                        Text { id: liveTag; anchors.centerIn: parent; text: "AO VIVO"; color: "white"; font.family: dc.font; font.pixelSize: 11; font.bold: true }
                    }
                }
                Column {
                    id: liveInfo
                    width: parent.width
                    spacing: 4
                    Text { width: parent.width; elide: Text.ElideRight; text: root.live ? root.live.name : ""; color: dc.header; font.family: dc.font; font.pixelSize: 16; font.weight: Font.DemiBold }
                    Text {
                        width: parent.width
                        wrapMode: Text.Wrap
                        color: dc.muted
                        font.family: dc.font
                        font.pixelSize: 13
                        text: {
                            if (!root.live) return ""
                            const names = root.live.viewerNames || []
                            return root.live.quality + " • " + (names.length ? "Assistindo: " + names.join(", ") : "Ninguém assistindo ainda.")
                        }
                    }
                }
            }

            // Assistir: transmissões do servidor
            Flickable {
                anchors.fill: parent
                visible: root.tab === 2
                contentHeight: watchColumn.implicitHeight
                clip: true
                ScrollBar.vertical: ScrollBar {}
                Column {
                    id: watchColumn
                    width: parent.width
                    spacing: 8
                    Text {
                        visible: root.others.length === 0
                        width: parent.width
                        wrapMode: Text.Wrap
                        color: dc.muted
                        font.family: dc.font
                        font.pixelSize: 14
                        text: root.connected ? "Ninguém está transmitindo no OpenSpeak agora." : "Sem conexão com o servidor do OpenSpeak."
                    }
                    Repeater {
                        model: [{ title: "NO SEU CANAL DE VOZ", list: root.inChannel }, { title: "OUTRAS TRANSMISSÕES", list: root.elsewhere }]
                        delegate: Column {
                            id: group
                            required property var modelData
                            width: watchColumn.width
                            spacing: 8
                            visible: group.modelData.list.length > 0
                            Caption { text: group.modelData.title + " — " + group.modelData.list.length; topPadding: 4 }
                            Repeater {
                                model: group.modelData.list
                                delegate: Rectangle {
                                    id: row
                                    required property var modelData
                                    readonly property bool watching: root.st.watching === row.modelData.id
                                    width: watchColumn.width
                                    height: 60
                                    radius: 8
                                    color: rowMouse.containsMouse ? dc.hover : dc.secondary
                                    MouseArea { id: rowMouse; anchors.fill: parent; hoverEnabled: true }
                                    Rectangle {
                                        id: dot
                                        anchors { left: parent.left; leftMargin: 14; verticalCenter: parent.verticalCenter }
                                        width: 36; height: 36; radius: 18
                                        color: row.modelData.fromDiscord ? dc.blurple : dc.green
                                        Text { anchors.centerIn: parent; text: (row.modelData.owner || "?").charAt(0).toUpperCase(); color: "white"; font.family: dc.font; font.pixelSize: 15; font.bold: true }
                                    }
                                    Column {
                                        anchors { left: dot.right; leftMargin: 12; right: watchButton.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                                        Text { width: parent.width; elide: Text.ElideRight; text: row.modelData.owner + (row.modelData.fromDiscord ? "" : "  •  app OpenSpeak"); color: dc.header; font.family: dc.font; font.pixelSize: 15; font.weight: Font.DemiBold }
                                        Text { width: parent.width; elide: Text.ElideRight; text: row.modelData.name + "  •  " + row.modelData.quality + "  •  " + row.modelData.viewers + " assistindo"; color: dc.muted; font.family: dc.font; font.pixelSize: 13 }
                                    }
                                    DcButton {
                                        id: watchButton
                                        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                                        implicitHeight: 32
                                        text: row.watching ? "Parar de assistir" : "Assistir"
                                        kind: row.watching ? "red" : "blurple"
                                        onClicked: {
                                            if (row.watching) {
                                                bridge.unwatch()
                                            } else {
                                                root.pendingWatch = row.modelData.id
                                                bridge.watch(row.modelData.id) // fecha quando o player abrir
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ------------------------------------------------------------ rodapé
        Rectangle {
            id: footer
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: root.isLive || root.tab === 2 ? 70 : 128
            color: dc.secondary

            // Resolução, fps e som, como as opções do compartilhar tela.
            Row {
                visible: !root.isLive && root.tab !== 2
                anchors { left: parent.left; leftMargin: 16; top: parent.top; topMargin: 14 }
                spacing: 28
                Column {
                    spacing: 6
                    Caption { text: "RESOLUÇÃO" }
                    Row {
                        spacing: 6
                        Pill { text: "720p"; on: root.resolution === "720p"; onClicked: root.setQuality("720p", root.fps) }
                        Pill { text: "1080p"; on: root.resolution === "1080p"; onClicked: root.setQuality("1080p", root.fps) }
                    }
                }
                Column {
                    spacing: 6
                    Caption { text: "TAXA DE QUADROS" }
                    Row {
                        spacing: 6
                        Pill { text: "30 FPS"; on: root.fps === 30; onClicked: root.setQuality(root.resolution, 30) }
                        Pill { text: "60 FPS"; on: root.fps === 60; onClicked: root.setQuality(root.resolution, 60) }
                    }
                }
                Column {
                    spacing: 6
                    Caption { text: "SOM" }
                    Row {
                        spacing: 8
                        height: 32
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 40; height: 24; radius: 12
                            color: bridge.audio ? dc.green : dc.faint
                            Rectangle {
                                width: 18; height: 18; radius: 9
                                anchors.verticalCenter: parent.verticalCenter
                                x: bridge.audio ? parent.width - width - 3 : 3
                                color: "white"
                                Behavior on x { NumberAnimation { duration: 120 } }
                            }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: bridge.audio = !bridge.audio }
                        }
                        Text { anchors.verticalCenter: parent.verticalCenter; text: "Som do computador"; color: dc.text; font.family: dc.font; font.pixelSize: 14 }
                    }
                }
            }

            Text {
                anchors { left: parent.left; leftMargin: 16; right: buttons.left; rightMargin: 12; verticalCenter: buttons.verticalCenter }
                elide: Text.ElideRight
                color: dc.muted
                font.family: dc.font
                font.pixelSize: 13
                text: root.isLive ? "Quem estiver no servidor do OpenSpeak, no app ou no Discord, pode assistir."
                    : root.tab === 2 ? ""
                    : root.starting ? "Iniciando a transmissão…"
                    : root.selected ? root.selected.label : "Escolha o que transmitir."
            }
            Row {
                id: buttons
                anchors { right: parent.right; rightMargin: 16; bottom: parent.bottom; bottomMargin: 16 }
                spacing: 8
                DcButton { text: "Cancelar"; kind: "link"; onClicked: panel.hidePanel() }
                DcButton {
                    visible: !root.isLive && root.tab !== 2
                    text: root.starting ? "Iniciando…" : "Transmitir"
                    kind: "blurple"
                    active: !!root.selected && !root.starting // sem conexão, a ponte explica no aviso
                    onClicked: root.goLive()
                }
                DcButton {
                    visible: root.isLive
                    text: "Parar transmissão"
                    kind: "red"
                    onClicked: bridge.stopLive()
                }
            }
        }
    }
}
