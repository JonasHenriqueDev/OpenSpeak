// Painel do OpenSpeak dentro do Discord (PanelController põe a janela sobre o Discord).
// Mesma cara do app (tema "Meia-noite"): à esquerda as telas e janelas com prévia, ou a
// própria transmissão quando está ao vivo; à direita o canal, a qualidade, o som e as
// transmissões de quem está no canal de voz. Arrastar pela barra de cima, Esc fecha.
import QtQuick
import QtQuick.Controls
import QtMultimedia

Item {
    id: root
    focus: true
    Keys.onEscapePressed: panel.hidePanel()

    // Cores do tema "Meia-noite" do app (client/qml/Theme.qml).
    QtObject {
        id: theme
        readonly property color background: "#0f131c"
        readonly property color panel: "#171d2b"
        readonly property color panel2: "#1c2333"
        readonly property color panel3: "#232b3e"
        readonly property color border: "#262e42"
        readonly property color borderStrong: "#333d55"
        readonly property color text: "#e3e7ef"
        readonly property color textDim: "#9aa3b5"
        readonly property color textFaint: "#6b7489"
        readonly property color accent: "#16bcfb"
        readonly property color accentSoft: Qt.rgba(0.086, 0.737, 0.984, 0.14)
        readonly property color accentText: "#09131c"
        readonly property color online: "#13f78d"
        readonly property color live: "#f0384b"
        readonly property color warn: "#f5a623"
        readonly property int radius: 8
    }

    readonly property var st: bridge.state
    readonly property bool connected: !!st.connected
    readonly property var live: st.live || null
    readonly property bool isLive: !!st.live
    // Entre o Transmitir e o servidor aceitar: a grade fica travada.
    property bool starting: false
    readonly property var others: (st.streams || []).filter(s => !s.mine)
    property int sourceTab: 0 // 0 telas, 1 janelas
    property var sourceList: []
    property var selected: null
    property var thumbnails: ({})

    function key(s) { return s.id + ":" + s.type }
    function refreshSources() {
        SourceThumbnails.stop()
        if (Screenshare.previewActive) Screenshare.closePreview()
        selected = null
        thumbnails = ({})
        sourceList = bridge.sources(sourceTab === 1 ? 3 : 2)
        SourceThumbnails.start(sourceList)
    }
    function pick(s) {
        selected = Screenshare.openPreview(s, 30) ? s : null
    }
    function goLive() {
        if (!selected || starting) return
        starting = true
        startingTimeout.restart()
        bridge.goLiveWith(selected)
    }
    Timer { id: startingTimeout; interval: 15000; onTriggered: root.starting = false }
    Connections {
        target: bridge
        // Erro no caminho (sem conexão, captura falhou): destrava.
        function onNoticeChanged() { if (bridge.notice !== "") root.starting = false }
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
        function onReady(key, image) {
            root.thumbnails = Object.assign({}, root.thumbnails, { [key]: image })
        }
    }
    Connections {
        target: Screenshare
        function onPreviewChanged() {
            if (!Screenshare.previewActive) root.selected = null
        }
    }
    onIsLiveChanged: {
        starting = false
        if (isLive) SourceThumbnails.stop() // as miniaturas não disputam com a captura ao vivo
        else if (panel.shown) refreshSources()
    }
    Component.onCompleted: if (panel.shown) refreshSources()

    // Ícones de traço do app (Icon.qml), sem depender do tema dele.
    component Glyph: Image {
        property string name
        property color tint: theme.text
        property int size: 18
        readonly property var paths: ({
            screen: '<rect x="2" y="4" width="20" height="13" rx="2"/><path d="M8 21h8M12 17v4"/>',
            window: '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 9h18"/>',
            stream: '<rect x="2" y="5" width="20" height="14" rx="2"/><path d="M10 9.5v5l4.5-2.5z" fill="CURRENT"/>',
            stop: '<rect x="6" y="6" width="12" height="12" rx="1.5"/>',
            play: '<path d="M7 5v14l12-7z"/>',
            users: '<circle cx="9" cy="8" r="3.2"/><path d="M3 20c0-3.3 2.7-6 6-6s6 2.7 6 6"/><circle cx="17" cy="9" r="2.4"/><path d="M16.5 14.2c2.6.2 4.5 2.6 4.5 5.8"/>',
            check: '<path d="M5 12l5 5 9-10"/>',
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
                + '" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round">'
                + body.replace(/CURRENT/g, c) + '</svg>')
        }
    }

    // Botão no estilo do app: destaque (accent), perigo (vermelho) ou contorno.
    component AppButton: Rectangle {
        id: btn
        property string text
        property string icon
        property bool primary: false
        property bool danger: false
        property bool active: true
        signal clicked()
        implicitWidth: row.implicitWidth + 28
        implicitHeight: 34
        radius: 6
        opacity: active ? 1 : 0.5
        readonly property color base: danger ? theme.live : primary ? theme.accent : "transparent"
        color: !active ? (primary || danger ? theme.panel3 : "transparent")
             : mouse.containsMouse ? (primary || danger ? Qt.lighter(base, 1.15) : theme.panel3) : base
        border.width: primary || danger ? 0 : 1
        border.color: theme.borderStrong
        readonly property color fg: !active ? theme.textFaint : primary ? theme.accentText : danger ? "white" : theme.text
        Row {
            id: row
            anchors.centerIn: parent
            spacing: 7
            Glyph { visible: btn.icon !== ""; name: btn.icon; tint: btn.fg; size: 15; anchors.verticalCenter: parent.verticalCenter }
            Text { text: btn.text; color: btn.fg; font.pixelSize: 13; font.bold: btn.primary || btn.danger; anchors.verticalCenter: parent.verticalCenter }
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: btn.active ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: if (btn.active) btn.clicked()
        }
    }

    component SectionLabel: Text {
        color: theme.textDim
        font.pixelSize: 11
        font.bold: true
        font.letterSpacing: 0.6
    }

    Rectangle {
        anchors.fill: parent
        radius: 12
        color: theme.panel
        border.color: theme.borderStrong
        clip: true

        // ---------------------------------------------------------------- barra de cima
        Rectangle {
            id: header
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 1 }
            height: 50
            radius: 12
            color: theme.panel
            Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: theme.border }
            MouseArea { anchors.fill: parent; onPressed: panel.startMove() }

            Row {
                anchors { left: parent.left; leftMargin: 18; verticalCenter: parent.verticalCenter }
                spacing: 10
                Glyph { name: "stream"; tint: theme.accent; size: 20; anchors.verticalCenter: parent.verticalCenter }
                Text { text: root.live ? "Sua transmissão" : "Transmitir tela"; color: theme.text; font.pixelSize: 16; font.bold: true; anchors.verticalCenter: parent.verticalCenter }
                Rectangle {
                    visible: !!root.live
                    anchors.verticalCenter: parent.verticalCenter
                    width: liveText.implicitWidth + 14; height: 20; radius: 4
                    color: theme.live
                    Text { id: liveText; anchors.centerIn: parent; text: "AO VIVO"; color: "white"; font.pixelSize: 10; font.bold: true }
                }
            }
            Rectangle {
                anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                width: 32; height: 32; radius: 6
                color: closeMouse.containsMouse ? theme.panel3 : "transparent"
                Glyph { anchors.centerIn: parent; name: "close"; tint: theme.textDim; size: 16 }
                MouseArea { id: closeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: panel.hidePanel() }
            }
        }

        // ---------------------------------------------------------------- aviso de erro
        Rectangle {
            id: noticeBar
            visible: bridge.notice !== ""
            anchors { left: parent.left; right: parent.right; top: header.bottom; margins: 12 }
            height: visible ? noticeText.implicitHeight + 16 : 0
            radius: 6
            color: Qt.rgba(0.94, 0.22, 0.29, 0.14)
            border.color: theme.live
            Row {
                anchors { left: parent.left; leftMargin: 10; right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                spacing: 8
                Glyph { name: "warning"; tint: theme.live; size: 15 }
                Text { id: noticeText; width: parent.width - 30; text: bridge.notice; color: theme.text; font.pixelSize: 12; wrapMode: Text.Wrap }
            }
            Timer { id: noticeTimer; interval: 8000; onTriggered: bridge.clearNotice() }
            Connections { target: bridge; function onNoticeChanged() { if (bridge.notice !== "") noticeTimer.restart() } }
        }

        // ---------------------------------------------------------------- lado direito
        Rectangle {
            id: side
            anchors { right: parent.right; top: noticeBar.visible ? noticeBar.bottom : header.bottom; bottom: footer.top; topMargin: noticeBar.visible ? 12 : 0 }
            width: 250
            color: "transparent"
            Rectangle { anchors { left: parent.left; top: parent.top; bottom: parent.bottom } width: 1; color: theme.border }

            Flickable {
                anchors.fill: parent
                anchors.leftMargin: 1
                contentHeight: sideColumn.implicitHeight + 32
                clip: true
                ScrollBar.vertical: ScrollBar {}

                Column {
                    id: sideColumn
                    x: 16; y: 16
                    width: parent.width - 32
                    spacing: 18

                    // Canal de voz e conexão
                    Column {
                        width: parent.width
                        spacing: 8
                        SectionLabel { text: "CANAL DE VOZ" }
                        Row {
                            spacing: 8
                            Rectangle {
                                width: 9; height: 9; radius: 5
                                anchors.verticalCenter: parent.verticalCenter
                                color: root.connected ? theme.online : root.st.room ? theme.warn : theme.textFaint
                            }
                            Text {
                                width: sideColumn.width - 17
                                wrapMode: Text.Wrap
                                color: theme.text
                                font.pixelSize: 13
                                text: !root.st.room ? "Fora de um canal de voz"
                                    : root.connected ? "Conectado ao OpenSpeak"
                                    : root.st.connecting ? "Conectando…" : "Desconectado"
                            }
                        }
                        Text {
                            visible: !!root.st.error
                            width: parent.width
                            wrapMode: Text.Wrap
                            color: theme.live
                            font.pixelSize: 12
                            text: root.st.error || ""
                        }
                        Text {
                            visible: !root.st.room
                            width: parent.width
                            wrapMode: Text.Wrap
                            color: theme.textDim
                            font.pixelSize: 12
                            text: "Entre num canal de voz para transmitir ou assistir."
                        }
                    }

                    // Qualidade
                    Column {
                        width: parent.width
                        spacing: 8
                        visible: !root.live
                        SectionLabel { text: "QUALIDADE" }
                        Repeater {
                            model: [
                                { id: "720p30", label: "720p", sub: "30 fps • 3 Mbps" },
                                { id: "1080p30", label: "1080p", sub: "30 fps • 6 Mbps" },
                                { id: "1080p60", label: "1080p", sub: "60 fps • 9 Mbps" }
                            ]
                            delegate: Rectangle {
                                required property var modelData
                                readonly property bool on: bridge.quality === modelData.id
                                width: sideColumn.width; height: 40; radius: 6
                                color: on ? theme.accentSoft : qMouse.containsMouse ? theme.panel3 : theme.panel2
                                border.width: on ? 2 : 1
                                border.color: on ? theme.accent : theme.border
                                Column {
                                    anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                                    Text { text: modelData.label; color: theme.text; font.pixelSize: 13; font.bold: true }
                                    Text { text: modelData.sub; color: theme.textDim; font.pixelSize: 11 }
                                }
                                Rectangle {
                                    visible: parent.on
                                    anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                                    width: 20; height: 20; radius: 10; color: theme.accent
                                    Glyph { anchors.centerIn: parent; name: "check"; tint: theme.accentText; size: 13 }
                                }
                                MouseArea { id: qMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: bridge.quality = modelData.id }
                            }
                        }
                    }

                    // Som do computador
                    Item {
                        width: parent.width
                        height: 38
                        visible: !root.live
                        Column {
                            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
                            Text { text: "Som do computador"; color: theme.text; font.pixelSize: 13 }
                            Text { text: "Sem o som do Discord."; color: theme.textDim; font.pixelSize: 11 }
                        }
                        Rectangle {
                            id: toggle
                            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                            width: 40; height: 22; radius: 11
                            color: bridge.audio ? theme.accent : theme.panel3
                            border.color: bridge.audio ? theme.accent : theme.borderStrong
                            Rectangle {
                                width: 16; height: 16; radius: 8
                                anchors.verticalCenter: parent.verticalCenter
                                x: bridge.audio ? parent.width - width - 3 : 3
                                color: bridge.audio ? theme.accentText : theme.textDim
                                Behavior on x { NumberAnimation { duration: 120 } }
                            }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: bridge.audio = !bridge.audio }
                        }
                    }

                    // Transmissões dos outros no canal
                    Column {
                        width: parent.width
                        spacing: 8
                        SectionLabel { text: "NO CANAL" }
                        Text {
                            visible: root.others.length === 0
                            width: parent.width
                            wrapMode: Text.Wrap
                            color: theme.textFaint
                            font.pixelSize: 12
                            text: "Ninguém mais está transmitindo pelo OpenSpeak."
                        }
                        Repeater {
                            model: root.others
                            delegate: Rectangle {
                                id: streamCard
                                required property var modelData
                                readonly property bool watching: root.st.watching === modelData.id
                                width: sideColumn.width
                                height: streamCol.implicitHeight + 20
                                radius: 6
                                color: theme.panel2
                                border.color: watching ? theme.accent : theme.border
                                Column {
                                    id: streamCol
                                    x: 10; y: 10
                                    width: parent.width - 20
                                    spacing: 6
                                    Text { width: parent.width; elide: Text.ElideRight; text: modelData.owner; color: theme.text; font.pixelSize: 13; font.bold: true }
                                    Text { width: parent.width; elide: Text.ElideRight; text: modelData.name; color: theme.textDim; font.pixelSize: 12 }
                                    Row {
                                        spacing: 6
                                        Glyph { name: "users"; tint: theme.textFaint; size: 13; anchors.verticalCenter: parent.verticalCenter }
                                        Text { text: modelData.viewers + " • " + modelData.quality; color: theme.textFaint; font.pixelSize: 11; anchors.verticalCenter: parent.verticalCenter }
                                    }
                                    AppButton {
                                        width: parent.width
                                        text: streamCard.watching ? "Parar de assistir" : "Assistir"
                                        icon: streamCard.watching ? "stop" : "play"
                                        primary: !streamCard.watching
                                        onClicked: streamCard.watching ? bridge.unwatch() : bridge.watch(modelData.id)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ---------------------------------------------------------------- lado esquerdo
        Item {
            id: main
            anchors { left: parent.left; right: side.left; top: side.top; bottom: footer.top; margins: 16 }

            // Ao vivo: a própria transmissão
            Column {
                anchors.fill: parent
                visible: !!root.live
                spacing: 12
                Rectangle {
                    width: parent.width
                    height: Math.min(parent.height - liveInfo.implicitHeight - 12, width * 9 / 16)
                    radius: theme.radius
                    color: "#090c12"
                    border.color: theme.live
                    border.width: 2
                    VideoOutput {
                        id: ownVideo
                        anchors.fill: parent
                        anchors.margins: 2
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
                }
                Column {
                    id: liveInfo
                    width: parent.width
                    spacing: 4
                    Text { width: parent.width; elide: Text.ElideRight; text: root.live ? root.live.name : ""; color: theme.text; font.pixelSize: 15; font.bold: true }
                    Text {
                        width: parent.width
                        wrapMode: Text.Wrap
                        color: theme.textDim
                        font.pixelSize: 12
                        text: {
                            if (!root.live) return ""
                            const names = root.live.viewerNames || []
                            return root.live.quality + " • " + (names.length ? "Assistindo: " + names.join(", ")
                                                                              : "Ninguém assistindo ainda. Quem está no canal de voz e tem o plugin vê em \"No canal\".")
                        }
                    }
                }
            }

            // Fora do ar: telas e janelas com prévia
            Item {
                anchors.fill: parent
                visible: !root.live

                Row {
                    id: tabs
                    spacing: 6
                    Repeater {
                        model: [{ label: "Telas", icon: "screen" }, { label: "Janelas", icon: "window" }]
                        delegate: Rectangle {
                            required property var modelData
                            required property int index
                            readonly property bool on: root.sourceTab === index
                            width: tabRow.implicitWidth + 24; height: 32; radius: 6
                            color: on ? theme.accentSoft : tabMouse.containsMouse ? theme.panel3 : "transparent"
                            border.color: on ? theme.accent : theme.border
                            Row {
                                id: tabRow
                                anchors.centerIn: parent
                                spacing: 7
                                Glyph { name: modelData.icon; tint: parent.parent.on ? theme.accent : theme.textDim; size: 15; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: modelData.label; color: parent.parent.on ? theme.text : theme.textDim; font.pixelSize: 13; anchors.verticalCenter: parent.verticalCenter }
                            }
                            MouseArea {
                                id: tabMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: if (root.sourceTab !== index) { root.sourceTab = index; root.refreshSources() }
                            }
                        }
                    }
                }
                Rectangle {
                    anchors { right: parent.right; verticalCenter: tabs.verticalCenter }
                    width: 32; height: 32; radius: 6
                    color: refreshMouse.containsMouse ? theme.panel3 : "transparent"
                    Glyph { anchors.centerIn: parent; name: "refresh"; tint: theme.textDim; size: 16 }
                    MouseArea { id: refreshMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: root.refreshSources() }
                    ToolTip.visible: refreshMouse.containsMouse
                    ToolTip.text: "Atualizar a lista"
                }

                GridView {
                    id: grid
                    anchors { left: parent.left; right: parent.right; top: tabs.bottom; bottom: parent.bottom; topMargin: 10 }
                    clip: true
                    cellWidth: width / Math.max(2, Math.floor(width / 230))
                    cellHeight: cellWidth * 9 / 16 + 44
                    model: root.sourceList
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Item {
                        id: card
                        required property var modelData
                        readonly property string key: root.key(modelData)
                        readonly property bool isSelected: !!root.selected && root.key(root.selected) === key
                        width: grid.cellWidth
                        height: grid.cellHeight
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 5
                            radius: theme.radius
                            color: card.isSelected ? theme.accentSoft : cardMouse.containsMouse ? theme.panel3 : theme.panel2
                            border.width: card.isSelected ? 2 : 1
                            border.color: card.isSelected ? theme.accent : cardMouse.containsMouse ? theme.borderStrong : theme.border
                            Rectangle {
                                id: cardImage
                                anchors { top: parent.top; left: parent.left; right: parent.right; margins: 6 }
                                height: width * 9 / 16
                                color: "#090c12"
                                radius: 4
                                Image {
                                    anchors.fill: parent
                                    source: root.thumbnails[card.key] || ""
                                    fillMode: Image.PreserveAspectFit
                                    visible: !card.isSelected
                                }
                                VideoOutput {
                                    id: cardVideo
                                    anchors.fill: parent
                                    visible: card.isSelected
                                    fillMode: VideoOutput.PreserveAspectFit
                                }
                                Column {
                                    anchors.centerIn: parent
                                    spacing: 8
                                    visible: !card.isSelected && !root.thumbnails[card.key]
                                    Glyph { anchors.horizontalCenter: parent.horizontalCenter; name: root.sourceTab === 1 ? "window" : "screen"; tint: theme.textFaint; size: 28 }
                                    Text {
                                        text: root.thumbnails[card.key] === undefined ? "Carregando prévia…" : "Prévia indisponível"
                                        font.pixelSize: 11; color: theme.textFaint
                                    }
                                }
                            }
                            Text {
                                anchors { top: cardImage.bottom; bottom: parent.bottom; left: parent.left; right: parent.right; leftMargin: 10; rightMargin: card.isSelected ? 34 : 10 }
                                verticalAlignment: Text.AlignVCenter
                                text: card.modelData.label
                                elide: Text.ElideRight
                                font.pixelSize: 12
                                color: card.isSelected ? theme.text : theme.textDim
                            }
                            Rectangle {
                                visible: card.isSelected
                                anchors { right: parent.right; bottom: parent.bottom; margins: 8 }
                                width: 22; height: 22; radius: 11; color: theme.accent
                                Glyph { anchors.centerIn: parent; name: "check"; tint: theme.accentText; size: 14 }
                            }
                            MouseArea {
                                id: cardMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                enabled: !root.starting
                                onClicked: root.pick(card.modelData)
                                onDoubleClicked: { root.pick(card.modelData); root.goLive() }
                            }
                            ToolTip.visible: cardMouse.containsMouse
                            ToolTip.text: card.modelData.label
                        }
                        onIsSelectedChanged: {
                            if (isSelected) Screenshare.attachPreview(cardVideo.videoSink)
                            else Screenshare.detachPreview(cardVideo.videoSink)
                        }
                        Component.onCompleted: if (isSelected) Screenshare.attachPreview(cardVideo.videoSink)
                        Component.onDestruction: Screenshare.detachPreview(cardVideo.videoSink)
                    }
                    Text {
                        anchors.centerIn: parent
                        visible: grid.count === 0
                        text: "Nenhuma tela ou janela disponível."
                        color: theme.textDim
                    }
                }
            }
        }

        // ---------------------------------------------------------------- rodapé
        Item {
            id: footer
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 62
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: theme.border }
            Text {
                anchors { left: parent.left; leftMargin: 18; right: buttons.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                elide: Text.ElideRight
                color: theme.textDim
                font.pixelSize: 12
                text: root.live ? "Só quem está no seu canal de voz consegue assistir."
                    : root.starting ? "Iniciando a transmissão…"
                    : root.selected ? root.selected.label : "Escolha uma tela ou janela."
            }
            Row {
                id: buttons
                anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
                spacing: 8
                AppButton { text: "Fechar"; onClicked: panel.hidePanel() }
                AppButton {
                    visible: !root.live
                    text: root.starting ? "Iniciando…" : "Transmitir"
                    icon: "stream"
                    primary: true
                    active: !!root.selected && !root.starting // sem conexão, a ponte explica no aviso
                    onClicked: root.goLive()
                }
                AppButton {
                    visible: !!root.live
                    text: "Parar transmissão"
                    icon: "stop"
                    danger: true
                    onClicked: bridge.stopLive()
                }
            }
        }
    }
}
