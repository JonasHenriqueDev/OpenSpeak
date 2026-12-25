import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

// Chat de texto do servidor (TEXT_CHAT), no estilo do Discord: mensagens agrupadas
// por autor, foto e nome colorido no começo de cada bloco, imagens e GIFs inline.
Rectangle {
    id: root
    color: Theme.panel
    signal closeRequested()

    property bool stickToEnd: true
    property string error: ""

    function focusInput() { input.forceActiveFocus() }

    function pad(n) { return n < 10 ? "0" + n : "" + n }
    function clock(t) { const d = new Date(t); return pad(d.getHours()) + ":" + pad(d.getMinutes()) }
    function sameDay(a, b) { return a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth() && a.getDate() === b.getDate() }
    function stamp(t) {
        const d = new Date(t), today = new Date(), yesterday = new Date()
        yesterday.setDate(today.getDate() - 1)
        if (sameDay(d, today)) return "Hoje às " + clock(t)
        if (sameDay(d, yesterday)) return "Ontem às " + clock(t)
        return pad(d.getDate()) + "/" + pad(d.getMonth() + 1) + "/" + d.getFullYear() + " " + clock(t)
    }
    function dayLabel(t) {
        const months = ["janeiro", "fevereiro", "março", "abril", "maio", "junho", "julho", "agosto",
                        "setembro", "outubro", "novembro", "dezembro"]
        const d = new Date(t)
        return d.getDate() + " de " + months[d.getMonth()] + " de " + d.getFullYear()
    }
    // Texto puro → HTML seguro: escapa tudo e só então transforma endereços em links.
    function richText(text) {
        const escaped = text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;")
        // O link para antes de <, > e aspas (já escapados) e de pontuação no fim.
        const linked = escaped.replace(/\bhttps?:\/\/(?:(?!&(?:lt|gt|quot);)[^\s<])+/g, function(match) {
            const url = match.replace(/[.,;:!?)\]']+$/, "")
            return '<a href="' + url + '" style="color:' + Theme.accent + '; text-decoration:none">' + url + "</a>"
                    + match.slice(url.length)
        })
        return linked.replace(/\n/g, "<br>")
    }
    // Minhas mensagens: mesmo uid e apelido (é o que o servidor confere para editar e apagar).
    readonly property var me: { Server.ownChannel; return Server.clientCard(Server.ownClid) }
    function isMine(uid, nickname) {
        return !!me.uid && uid === me.uid && nickname.toLowerCase() === (me.nickname || "").toLowerCase()
    }
    property int editingId: -1
    property string editDraft: "" // texto do campo de edição (começa com o da mensagem)
    // Edição enviada: se o servidor recusar (limite, tamanho), reabre com o texto digitado.
    property int pendingEditId: -1
    property string pendingEditText: ""
    Timer { id: pendingEditTimer; interval: 5000; onTriggered: root.pendingEditId = -1 }
    function startEdit(id, text) {
        root.error = ""
        root.editDraft = text || ""
        root.editingId = id
    }
    function saveEdit(id, text, original, hasImage) {
        const trimmed = text.trim()
        root.editingId = -1
        if (trimmed === original.trim())
            return
        if (!trimmed && !hasImage) {
            deleteDialog.ask(id, "", original, false) // como no Discord: apagar o texto todo vira apagar
        } else {
            root.pendingEditId = id
            root.pendingEditText = trimmed
            pendingEditTimer.restart()
            Server.editChat(id, trimmed)
        }
        Qt.callLater(input.forceActiveFocus)
    }
    // Seta para cima no campo vazio edita a minha última mensagem.
    function editLastOwn() {
        for (let i = list.count - 1; i >= 0; --i) {
            const item = list.itemAtIndex(i)
            if (item && item.mine) {
                list.positionViewAtIndex(i, ListView.Contain)
                startEdit(item.messageId, item.text)
                return true
            }
        }
        return false
    }

    // O campo só é limpo quando o servidor aceita: recusado (limite, tamanho), o texto continua lá.
    property string sentText: ""
    property bool sending: false
    function sent(text) {
        root.error = ""
        root.sentText = text
        root.sending = true
        root.stickToEnd = true
    }
    function send() {
        const text = input.text.trim()
        if (!text || root.sending)
            return
        sent(text)
        Server.sendChat(text)
    }
    function sendFiles(urls) {
        if (urls.length > 5) {
            root.error = "Mande no máximo 5 imagens de cada vez."
            return
        }
        const text = input.text.trim()
        root.error = ""
        for (let i = 0; i < urls.length; ++i) {
            if (i === 0)
                sent(text)
            if (!Server.sendChatImage(urls[i], i === 0 ? text : "")) {
                root.sending = false
                root.error = "Não deu para abrir esse arquivo como imagem."
                return
            }
        }
    }

    Connections {
        target: Server
        function onChatSendResult(ok, error) {
            if (!ok && root.pendingEditId >= 0) {
                root.startEdit(root.pendingEditId, root.pendingEditText)
                root.pendingEditId = -1
            }
            if (ok && root.sending && input.text.trim() === root.sentText)
                input.clear()
            root.sending = false
            if (!ok)
                root.error = error
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // -------------------------------------------------------- cabeçalho
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 48
            color: Theme.panel
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.border }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 8
                spacing: 8
                Icon { name: "channel"; color: Theme.textDim; size: 20 }
                Label {
                    Layout.fillWidth: true
                    text: "chat"
                    color: Theme.text
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                ToolButton {
                    id: pinsButton
                    objectName: "chatPins"
                    padding: 3
                    contentItem: Item { implicitWidth: 18; implicitHeight: 18 }
                    Icon { anchors.centerIn: parent; name: "pin"; color: pinsPopup.opened ? Theme.text : Theme.textDim }
                    Label {
                        visible: Server.chat.pinned.length > 0
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        text: Server.chat.pinned.length
                        color: Theme.gold
                        font.pixelSize: 9
                        font.weight: Font.Bold
                    }
                    Accessible.name: "Mensagens fixadas"
                    ToolTip.visible: hovered
                    ToolTip.text: "Mensagens fixadas"
                    hoverEnabled: true
                    onClicked: pinsPopup.opened ? pinsPopup.close() : pinsPopup.open()
                }
                ToolButton {
                    objectName: "chatClose"
                    padding: 3
                    contentItem: Item { implicitWidth: 18; implicitHeight: 18 }
                    Icon { anchors.centerIn: parent; name: "close"; color: Theme.textDim }
                    Accessible.name: "Fechar chat"
                    ToolTip.visible: hovered
                    ToolTip.text: "Fechar chat"
                    hoverEnabled: true
                    onClicked: root.closeRequested()
                }
            }
        }

        // -------------------------------------------------------- mensagens
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: list
                objectName: "chatList"
                anchors.fill: parent
                clip: true
                model: Server.chat
                boundsBehavior: Flickable.StopAtBounds
                bottomMargin: 12
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                readonly property bool atEnd: contentHeight <= height || contentY + height >= contentHeight + originY - 48
                onMovementEnded: root.stickToEnd = atEnd
                onCountChanged: if (root.stickToEnd) Qt.callLater(list.positionViewAtEnd)
                Connections {
                    // No teto de 200 a mais antiga sai junto e o count não muda.
                    target: Server.chat
                    function onRowsInserted() { if (root.stickToEnd) Qt.callLater(list.positionViewAtEnd) }
                }
                onHeightChanged: if (root.stickToEnd) Qt.callLater(list.positionViewAtEnd)
                Component.onCompleted: Qt.callLater(list.positionViewAtEnd)

                header: Item {
                    width: list.width
                    height: welcome.implicitHeight + 32
                    ColumnLayout {
                        id: welcome
                        x: 16
                        y: 20
                        width: parent.width - 32
                        spacing: 6
                        Rectangle {
                            width: 56; height: 56; radius: 28
                            color: Theme.panel3
                            Icon { anchors.centerIn: parent; name: "channel"; size: 30; color: Theme.text }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: "Bem-vindo(a) ao #chat!"
                            color: Theme.text
                            font.pixelSize: 20
                            font.weight: Font.Bold
                            wrapMode: Text.Wrap
                        }
                        Label {
                            Layout.fillWidth: true
                            text: "Aqui todo mundo do servidor conversa. Dá para mandar texto, imagens e GIFs (arraste, cole com Ctrl+V ou use o +). Passe o mouse numa mensagem para fixar, editar ou apagar."
                            color: Theme.textDim
                            wrapMode: Text.Wrap
                        }
                    }
                }

                delegate: Item {
                    id: row
                    required property int index
                    required property int messageId
                    required property int clid
                    required property string nickname
                    required property string name
                    required property string nameColor
                    required property double time
                    required property string text
                    required property string imageType
                    required property int imageWidth
                    required property int imageHeight
                    required property string imageSource
                    required property string imageState
                    required property bool header
                    required property bool newDay
                    required property string uid
                    required property double edited
                    required property bool pinned
                    required property string pinnedBy

                    // Quem ainda está na sala aparece com a foto e a cor atuais.
                    // O clid é reaproveitado: só vale se ainda for a mesma pessoa.
                    readonly property var person: {
                        Server.ownChannel
                        const card = Server.clientCard(row.clid)
                        const same = card.uid === row.uid && (card.nickname || "").toLowerCase() === row.nickname.toLowerCase()
                        return same ? card : ({})
                    }
                    readonly property string shownName: person.name || row.name
                    readonly property string shownColor: person.clid ? (person.color || "") : row.nameColor
                    readonly property bool mine: root.isMine(row.uid, row.nickname)
                    readonly property bool editing: root.editingId === row.messageId

                    width: list.width
                    height: body.implicitHeight + (row.header ? 14 : 2)

                    Rectangle {
                        anchors.fill: parent
                        anchors.topMargin: row.header ? 12 : 0
                        color: row.editing ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.06)
                             : row.pinned ? Qt.rgba(Theme.gold.r, Theme.gold.g, Theme.gold.b, 0.05)
                             : rowHover.hovered ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.04) : "transparent"
                    }
                    HoverHandler { id: rowHover }

                    // Ações ao passar o mouse, no canto como no Discord: fixar, editar e apagar.
                    Rectangle {
                        objectName: "chatActions"
                        z: 2
                        visible: (rowHover.hovered || actionsHover.hovered) && !row.editing
                        anchors.right: parent.right
                        anchors.rightMargin: 14
                        y: (row.header ? 12 : 0) - 14
                        width: actionsRow.implicitWidth + 4
                        height: 30
                        radius: 6
                        color: Theme.panel2
                        border.color: Theme.border
                        HoverHandler { id: actionsHover }
                        Row {
                            id: actionsRow
                            anchors.centerIn: parent
                            Repeater {
                                model: [
                                    { key: "pin", icon: "pin", tip: row.pinned ? "Desafixar" : "Fixar", show: true },
                                    { key: "edit", icon: "pen", tip: "Editar", show: row.mine },
                                    { key: "delete", icon: "trash", tip: "Apagar (Shift: sem confirmar)", show: row.mine },
                                ]
                                delegate: ToolButton {
                                    required property var modelData
                                    visible: modelData.show
                                    implicitWidth: 28
                                    implicitHeight: 26
                                    padding: 0
                                    hoverEnabled: true
                                    contentItem: Item {}
                                    background: Rectangle { radius: 4; color: parent.hovered ? Theme.panel3 : "transparent" }
                                    Icon {
                                        anchors.centerIn: parent
                                        name: modelData.icon
                                        size: 16
                                        color: modelData.key === "delete" && parent.hovered ? Theme.danger
                                             : modelData.key === "pin" && row.pinned ? Theme.gold : Theme.textDim
                                    }
                                    Accessible.name: modelData.tip
                                    ToolTip.visible: hovered
                                    ToolTip.text: modelData.tip
                                    onClicked: {
                                        if (modelData.key === "pin")
                                            Server.pinChat(row.messageId, !row.pinned)
                                        else if (modelData.key === "edit")
                                            root.startEdit(row.messageId, row.text)
                                        else if (Qt.application.keyboardModifiers & Qt.ShiftModifier)
                                            Server.deleteChat(row.messageId)
                                        else
                                            deleteDialog.ask(row.messageId, row.shownName, row.text, row.imageType.length > 0)
                                    }
                                }
                            }
                        }
                    }

                    ColumnLayout {
                        id: body
                        x: 0
                        y: row.header ? 12 : 1
                        width: parent.width
                        spacing: 0

                        // Divisor com a data, como no Discord.
                        RowLayout {
                            visible: row.newDay
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            Layout.bottomMargin: 10
                            spacing: 8
                            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }
                            Label { text: root.dayLabel(row.time); color: Theme.textFaint; font.pixelSize: 11; font.weight: Font.DemiBold }
                            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            Layout.rightMargin: 16
                            spacing: 12

                            // Coluna da foto: no começo do bloco, a foto; nas seguintes, a hora ao passar o mouse.
                            Item {
                                Layout.preferredWidth: 40
                                Layout.preferredHeight: row.header ? 40 : timeHint.implicitHeight
                                Layout.alignment: Qt.AlignTop
                                Avatar {
                                    visible: row.header
                                    size: 40
                                    source: row.person.avatar || ""
                                    name: row.shownName
                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: !!row.person.clid
                                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: profileCard.openFor(row.person, parent)
                                    }
                                }
                                Icon {
                                    visible: row.pinned && !row.header && !rowHover.hovered
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.topMargin: 2
                                    name: "pin"
                                    size: 12
                                    color: Theme.gold
                                }
                                Label {
                                    id: timeHint
                                    visible: !row.header && rowHover.hovered
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.topMargin: 3
                                    text: root.clock(row.time)
                                    color: Theme.textFaint
                                    font.pixelSize: 10
                                }
                            }

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                RowLayout {
                                    visible: row.header
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Label {
                                        objectName: "chatAuthor"
                                        textFormat: Text.PlainText; text: row.shownName
                                        color: row.shownColor || Theme.text
                                        font.pixelSize: 15
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: implicitWidth
                                        Layout.fillWidth: true
                                        MouseArea {
                                            anchors.fill: parent
                                            enabled: !!row.person.clid
                                            cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                            onClicked: profileCard.openFor(row.person, parent)
                                        }
                                    }
                                    Label {
                                        text: root.stamp(row.time)
                                        color: Theme.textFaint
                                        font.pixelSize: 11
                                    }
                                    Icon {
                                        visible: row.pinned
                                        name: "pin"
                                        size: 12
                                        color: Theme.gold
                                        HoverHandler { id: pinHover }
                                        ToolTip.visible: pinHover.hovered
                                        ToolTip.text: row.pinnedBy ? "Fixada por " + row.pinnedBy : "Fixada"
                                    }
                                    Item { Layout.fillWidth: true }
                                }
                                // Edição na própria linha: Enter salva, Esc cancela.
                                ColumnLayout {
                                    visible: row.editing
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: Math.min(160, Math.max(40, editInput.implicitHeight))
                                        radius: 8
                                        color: Theme.panel3
                                        ScrollView {
                                            anchors.fill: parent
                                            TextArea {
                                                id: editInput
                                                objectName: "chatEditInput"
                                                // Rolar para longe recria a linha: o que foi digitado fica no rascunho.
                                                onTextChanged: if (row.editing) root.editDraft = text
                                                Component.onCompleted: if (row.editing) {
                                                    text = root.editDraft
                                                    cursorPosition = length
                                                }
                                                color: Theme.text
                                                wrapMode: TextArea.Wrap
                                                font.pixelSize: 14
                                                background: null
                                                topPadding: 10
                                                bottomPadding: 10
                                                Keys.onPressed: function(event) {
                                                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !(event.modifiers & Qt.ShiftModifier)) {
                                                        root.saveEdit(row.messageId, editInput.text, row.text, row.imageType.length > 0)
                                                        event.accepted = true
                                                    } else if (event.key === Qt.Key_Escape) {
                                                        root.editingId = -1
                                                        event.accepted = true
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    Label {
                                        text: "Esc para cancelar • Enter para salvar"
                                        color: Theme.textFaint
                                        font.pixelSize: 11
                                    }
                                    Connections {
                                        target: root
                                        function onEditingIdChanged() {
                                            if (root.editingId === row.messageId) {
                                                editInput.text = root.editDraft
                                                editInput.forceActiveFocus()
                                                editInput.cursorPosition = editInput.length
                                            }
                                        }
                                    }
                                }
                                TextEdit {
                                    objectName: "chatText"
                                    visible: (row.text.length > 0 || row.edited > 0) && !row.editing
                                    Layout.fillWidth: true
                                    readOnly: true
                                    selectByMouse: true
                                    wrapMode: TextEdit.Wrap
                                    textFormat: TextEdit.RichText
                                    text: root.richText(row.text)
                                          + (row.edited > 0 ? (row.text ? " " : "") + '<span style="color:' + Theme.textFaint + '; font-size:11px">(editado)</span>' : "")
                                    color: Theme.text
                                    selectedTextColor: Theme.onAccent
                                    selectionColor: Theme.accent
                                    font.pixelSize: 14
                                    onLinkActivated: function(link) {
                                        if (/^https?:\/\//.test(link))
                                            Qt.openUrlExternally(link)
                                    }
                                    HoverHandler { cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.IBeamCursor }
                                }
                                // Imagem/GIF: o tamanho vem na mensagem, então o espaço é reservado antes de baixar.
                                Item {
                                    id: picture
                                    visible: row.imageType.length > 0
                                    Layout.topMargin: 4
                                    readonly property real maxW: Math.min(340, list.width - 100)
                                    readonly property real maxH: 300
                                    readonly property real srcW: row.imageWidth > 0 ? row.imageWidth : 320
                                    readonly property real srcH: row.imageHeight > 0 ? row.imageHeight : 200
                                    readonly property real scale: Math.min(1, maxW / srcW, maxH / srcH)
                                    Layout.preferredWidth: Math.max(48, Math.round(srcW * scale))
                                    Layout.preferredHeight: Math.max(32, Math.round(srcH * scale))
                                    Component.onCompleted: if (row.imageType) Server.loadChatImage(row.messageId)

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: 8
                                        color: Theme.panel3
                                        visible: row.imageState !== "ready"
                                        Label {
                                            anchors.centerIn: parent
                                            width: parent.width - 12
                                            horizontalAlignment: Text.AlignHCenter
                                            wrapMode: Text.Wrap
                                            text: row.imageState === "expired" ? "Imagem expirada" : "Carregando…"
                                            color: Theme.textFaint
                                            font.pixelSize: 12
                                        }
                                    }
                                    Loader {
                                        anchors.fill: parent
                                        active: row.imageState === "ready"
                                        sourceComponent: row.imageType === "gif" ? gifComp : stillComp
                                    }
                                    Component {
                                        id: stillComp
                                        Image {
                                            source: row.imageSource
                                            fillMode: Image.PreserveAspectFit
                                            asynchronous: true
                                            sourceSize.width: picture.width * 2
                                        }
                                    }
                                    Component {
                                        id: gifComp
                                        AnimatedImage {
                                            source: row.imageSource
                                            fillMode: Image.PreserveAspectFit
                                            asynchronous: true // com cache: o data: URL não volta ao início, e sem ele o GIF toca uma vez só
                                        }
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        enabled: row.imageState === "ready"
                                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                        onClicked: viewer.show(row.imageSource, row.imageType === "gif")
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Voltar para as mensagens novas depois de rolar para cima.
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 10
                visible: !list.atEnd && list.count > 0
                text: "Ir para as mensagens recentes"
                onClicked: { root.stickToEnd = true; list.positionViewAtEnd() }
            }

            DropArea {
                id: drop
                anchors.fill: parent
                keys: ["text/uri-list"]
                onDropped: function(event) {
                    if (event.hasUrls) {
                        root.sendFiles(event.urls)
                        event.acceptProposedAction()
                    }
                }
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: 8
                visible: drop.containsDrag
                radius: 10
                color: Theme.accentSoft
                border.color: Theme.accent
                border.width: 2
                Label {
                    anchors.centerIn: parent
                    text: "Solte para enviar no #chat"
                    color: Theme.text
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
            }
        }

        // -------------------------------------------------------- composição
        Label {
            visible: root.error.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            text: root.error
            color: Theme.danger
            font.pixelSize: 12
            wrapMode: Text.Wrap
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.margins: 12
            Layout.topMargin: 6
            // O campo já traz 12 px em cima e embaixo: a caixa acompanha a altura dele,
            // e o + (6 px do topo) fica no eixo da primeira linha.
            Layout.preferredHeight: Math.min(160, Math.max(44, input.implicitHeight))
            radius: 8
            color: Theme.panel3

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                spacing: 4

                ToolButton {
                    objectName: "chatAttach"
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 6
                    implicitWidth: 32
                    implicitHeight: 32
                    padding: 0
                    contentItem: Item {}
                    background: Rectangle {
                        radius: 16
                        color: parent.hovered ? Theme.text : Theme.textDim
                        Icon { anchors.centerIn: parent; name: "plus"; size: 18; color: Theme.panel3 }
                    }
                    hoverEnabled: true
                    Accessible.name: "Enviar imagem ou GIF"
                    ToolTip.visible: hovered
                    ToolTip.text: "Enviar imagem ou GIF"
                    onClicked: picker.open()
                }

                ScrollView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    TextArea {
                        id: input
                        objectName: "chatInput"
                        placeholderText: "Conversar em #chat"
                        placeholderTextColor: Theme.textFaint
                        color: Theme.text
                        wrapMode: TextArea.Wrap
                        font.pixelSize: 14
                        background: null
                        topPadding: 12
                        bottomPadding: 12
                        Keys.onPressed: function(event) {
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !(event.modifiers & Qt.ShiftModifier)) {
                                root.send()
                                event.accepted = true
                            } else if (event.key === Qt.Key_Up && input.length === 0) {
                                event.accepted = root.editLastOwn()
                            } else if (event.key === Qt.Key_V && (event.modifiers & Qt.ControlModifier)) {
                                // Imagem na área de transferência vai direto; texto cola normalmente.
                                const text = input.text.trim()
                                root.sent(text)
                                if (Server.sendChatClipboardImage(text))
                                    event.accepted = true
                                else
                                    root.sending = false
                            }
                        }
                    }
                }

                Label {
                    visible: input.length > 1800
                    Layout.alignment: Qt.AlignBottom
                    Layout.bottomMargin: 12
                    text: 2000 - input.length
                    color: input.length > 2000 ? Theme.danger : Theme.textFaint
                    font.pixelSize: 11
                }
            }
        }
    }

    FileDialog {
        id: picker
        title: "Enviar imagem ou GIF"
        fileMode: FileDialog.OpenFiles
        nameFilters: ["Imagens e GIFs (*.png *.jpg *.jpeg *.webp *.bmp *.gif)"]
        onAccepted: root.sendFiles(selectedFiles)
    }

    ProfileCard { id: profileCard }

    // Confirmação de apagar, com a mensagem por baixo, como no Discord.
    Dialog {
        id: deleteDialog
        objectName: "chatDeleteDialog"
        property int messageId: -1
        property string preview: ""
        function ask(id, name, text, hasImage) {
            messageId = id
            preview = text ? text : (hasImage ? "(imagem)" : "")
            open()
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(420, parent ? parent.width - 40 : 420)
        modal: true
        title: "Apagar mensagem"
        background: Rectangle { radius: Theme.radius; color: Theme.panel; border.color: Theme.border }
        contentItem: ColumnLayout {
            spacing: 10
            Label {
                Layout.fillWidth: true
                text: "Tem certeza de que quer apagar esta mensagem? Ela some para todo mundo."
                color: Theme.textDim
                wrapMode: Text.Wrap
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: previewLabel.implicitHeight + 20
                radius: 6
                color: Theme.panel3
                Label {
                    id: previewLabel
                    anchors.fill: parent
                    anchors.margins: 10
                    text: deleteDialog.preview
                    color: Theme.text
                    wrapMode: Text.Wrap
                    maximumLineCount: 6
                    elide: Text.ElideRight
                }
            }
            Label {
                Layout.fillWidth: true
                text: "Dica: segure Shift ao clicar na lixeira para apagar sem esta pergunta."
                color: Theme.textFaint
                font.pixelSize: 11
                wrapMode: Text.Wrap
            }
        }
        footer: DialogButtonBox {
            background: null
            Button { text: "Cancelar"; DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
            Button {
                objectName: "chatDeleteConfirm"
                text: "Apagar"
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
        onAccepted: Server.deleteChat(messageId)
    }

    // Mensagens fixadas: lista abaixo do botão, como no Discord. Clicar leva até a mensagem.
    Popup {
        id: pinsPopup
        objectName: "chatPinsPopup"
        parent: pinsButton
        x: pinsButton.width - width
        y: pinsButton.height + 6
        width: Math.min(360, root.width - 16)
        height: Math.min(440, root.height - 70)
        padding: 0
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle { radius: Theme.radius; color: Theme.panel2; border.color: Theme.border }
        contentItem: ColumnLayout {
            spacing: 0
            Label {
                Layout.fillWidth: true
                Layout.margins: 12
                text: "Mensagens fixadas"
                color: Theme.text
                font.pixelSize: 15
                font.weight: Font.DemiBold
            }
            Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border }
            Label {
                visible: Server.chat.pinned.length === 0
                Layout.fillWidth: true
                Layout.margins: 16
                text: "Nenhuma mensagem fixada ainda. Passe o mouse numa mensagem e clique no alfinete para fixar."
                color: Theme.textDim
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                topMargin: 8
                bottomMargin: 8
                model: Server.chat.pinned
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: pinRow
                    required property var modelData
                    x: 8
                    width: ListView.view.width - 16
                    height: pinBody.implicitHeight + 16
                    radius: 6
                    color: pinHoverArea.hovered ? Theme.panel3 : Theme.panel
                    border.color: Theme.border
                    HoverHandler { id: pinHoverArea }
                    TapHandler {
                        onTapped: {
                            const rowIndex = Server.chat.rowOf(pinRow.modelData.id)
                            if (rowIndex >= 0) {
                                root.stickToEnd = false
                                list.positionViewAtIndex(rowIndex, ListView.Center)
                            }
                            pinsPopup.close()
                        }
                    }
                    ColumnLayout {
                        id: pinBody
                        x: 10
                        y: 8
                        width: parent.width - 20
                        spacing: 4
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                textFormat: Text.PlainText; text: pinRow.modelData.name || ""
                                color: pinRow.modelData.color || Theme.text
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                Layout.maximumWidth: 160
                            }
                            Label {
                                Layout.fillWidth: true
                                text: root.stamp(pinRow.modelData.time)
                                color: Theme.textFaint
                                font.pixelSize: 11
                                elide: Text.ElideRight
                            }
                            ToolButton {
                                implicitWidth: 24
                                implicitHeight: 24
                                padding: 0
                                hoverEnabled: true
                                contentItem: Item {}
                                Icon { anchors.centerIn: parent; name: "close"; size: 14; color: parent.hovered ? Theme.danger : Theme.textDim }
                                ToolTip.visible: hovered
                                ToolTip.text: "Desafixar"
                                onClicked: Server.pinChat(pinRow.modelData.id, false)
                            }
                        }
                        Label {
                            visible: !!pinRow.modelData.text
                            Layout.fillWidth: true
                            textFormat: Text.PlainText; text: pinRow.modelData.text || ""
                            color: Theme.text
                            wrapMode: Text.Wrap
                            maximumLineCount: 4
                            elide: Text.ElideRight
                        }
                        Image {
                            visible: !!pinRow.modelData.imageSource
                            source: pinRow.modelData.imageSource || ""
                            Layout.preferredWidth: Math.min(200, pinBody.width)
                            Layout.preferredHeight: 110
                            fillMode: Image.PreserveAspectFit
                            horizontalAlignment: Image.AlignLeft
                            asynchronous: true
                        }
                        Label {
                            visible: !pinRow.modelData.imageSource && !!pinRow.modelData.image
                            text: "Imagem"
                            color: Theme.textFaint
                            font.pixelSize: 12
                        }
                    }
                }
            }
        }
    }

    // Imagem em tamanho grande, por cima de tudo; clique ou Esc fecha.
    Popup {
        id: viewer
        property string source: ""
        property bool animated: false
        function show(src, gif) { source = src; animated = gif; open() }
        parent: Overlay.overlay
        x: 0
        y: 0
        width: parent ? parent.width : 0
        height: parent ? parent.height : 0
        modal: true
        padding: 40
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onClosed: source = ""
        background: Rectangle { color: Qt.rgba(0, 0, 0, 0.82) }
        contentItem: Item {
            Loader {
                anchors.fill: parent
                active: viewer.source.length > 0
                sourceComponent: viewer.animated ? bigGif : bigStill
            }
            Component { id: bigStill; Image { source: viewer.source; fillMode: Image.PreserveAspectFit; asynchronous: true } }
            Component { id: bigGif; AnimatedImage { source: viewer.source; fillMode: Image.PreserveAspectFit; asynchronous: true } }
            MouseArea { anchors.fill: parent; onClicked: viewer.close() }
        }
    }
}
