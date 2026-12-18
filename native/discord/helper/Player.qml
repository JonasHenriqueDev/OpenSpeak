// Player da transmissão assistida pelo Discord (PlayerController põe a janela
// sobre o Discord). Arrastar move, o canto redimensiona, duplo clique preenche.
// Embaixo, o volume como no app: trava em 100% e passa disso até 500%.
import QtQuick
import QtQuick.Controls
import QtMultimedia

Rectangle {
    id: root
    color: "black"

    readonly property string status: bridge.watchingStatus
    readonly property bool hovering: hover.hovered || volumeSlider.pressed
    property real unmutedVolume: 1

    VideoOutput {
        id: video
        anchors.fill: parent
        fillMode: VideoOutput.PreserveAspectFit
        Component.onCompleted: bridge.attachVideo(video.videoSink)
        Component.onDestruction: bridge.detachVideo(video.videoSink)
    }

    Text {
        anchors.centerIn: parent
        visible: root.status !== "playing"
        color: "#dbdee1"
        font.pixelSize: 15
        text: root.status === "error" ? "A transmissão não está disponível."
            : root.status === "reconnecting" ? "Reconectando…"
            : root.status === "waiting" ? "Esperando a transmissão aceitar…"
            : "Conectando…"
    }

    HoverHandler { id: hover }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton
        onPressed: player.startMove()
        onDoubleClicked: player.toggleFill()
    }

    // Barra de cima: aparece com o mouse em cima.
    Rectangle {
        id: bar
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 34
        opacity: root.hovering ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 120 } }
        gradient: Gradient {
            GradientStop { position: 0; color: "#cc000000" }
            GradientStop { position: 1; color: "#00000000" }
        }

        Text {
            anchors { left: parent.left; leftMargin: 12; right: buttons.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
            color: "white"
            elide: Text.ElideRight
            font.pixelSize: 13
            font.bold: true
            text: bridge.watchingTitle
        }

        Row {
            id: buttons
            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
            spacing: 2

            Repeater {
                model: [
                    { glyph: player.filling ? "⤓" : "⤢", tip: "fill" },
                    { glyph: "✕", tip: "close" }
                ]
                delegate: Rectangle {
                    required property var modelData
                    width: 28; height: 26; radius: 4
                    color: area.containsMouse ? (modelData.tip === "close" ? "#d83c3e" : "#40ffffff") : "transparent"
                    Text {
                        anchors.centerIn: parent
                        color: "white"
                        font.pixelSize: 14
                        text: parent.modelData.glyph
                    }
                    MouseArea {
                        id: area
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: parent.modelData.tip === "close" ? bridge.closePlayer() : player.toggleFill()
                    }
                }
            }
        }
    }

    // Barra de baixo: volume.
    Rectangle {
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 40
        opacity: root.hovering ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 120 } }
        gradient: Gradient {
            GradientStop { position: 0; color: "#00000000" }
            GradientStop { position: 1; color: "#cc000000" }
        }

        Row {
            anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
            spacing: 6

            Rectangle {
                width: 30; height: 26; radius: 4
                anchors.verticalCenter: parent.verticalCenter
                color: muteArea.containsMouse ? "#40ffffff" : "transparent"
                Text {
                    anchors.centerIn: parent
                    color: "white"
                    font.pixelSize: 15
                    text: bridge.volume === 0 ? "\u{1F507}" : bridge.volume > 1 ? "\u{1F50A}" : "\u{1F509}"
                }
                MouseArea {
                    id: muteArea
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: {
                        if (bridge.volume === 0) {
                            bridge.volume = root.unmutedVolume > 0 ? root.unmutedVolume : 1
                        } else {
                            root.unmutedVolume = bridge.volume
                            bridge.volume = 0
                        }
                    }
                }
            }

            VolumeSlider {
                id: volumeSlider
                anchors.verticalCenter: parent.verticalCenter
                width: 150
                from: 0; to: bridge.maxVolume
                onVolumeEdited: v => bridge.volume = v
                // O slider escreve no próprio value ao arrastar: um Binding volta a segui-lo.
                Binding on value { value: bridge.volume; when: !volumeSlider.pressed }
            }

            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: bridge.volume > 1 ? "#f0b232" : "white"
                font.pixelSize: 12
                text: Math.round(bridge.volume * 100) + "%"
            }
        }
    }

    // Canto de baixo à direita: redimensiona.
    MouseArea {
        anchors { right: parent.right; bottom: parent.bottom }
        width: 18; height: 18
        visible: !player.filling
        cursorShape: Qt.SizeFDiagCursor
        onPressed: player.startResize(Qt.RightEdge | Qt.BottomEdge)
        Canvas {
            anchors.fill: parent
            opacity: root.hovering ? 0.8 : 0
            onPaint: {
                const ctx = getContext("2d")
                ctx.strokeStyle = "white"
                ctx.lineWidth = 1.5
                for (let i = 0; i < 3; ++i) {
                    ctx.beginPath()
                    ctx.moveTo(width - 3, 5 + i * 4)
                    ctx.lineTo(5 + i * 4, height - 3)
                    ctx.stroke()
                }
            }
        }
    }
}
