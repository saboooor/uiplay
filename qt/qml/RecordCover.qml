import QtQuick

Rectangle {
    radius: 24
    color: Qt.tint(palette.base, Qt.rgba(palette.highlight.r, palette.highlight.g,
                                         palette.highlight.b, 0.14))

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width, parent.height) * 0.81
        height: width
        radius: width / 2
        rotation: -35
        gradient: Gradient {
            GradientStop { position: 0; color: "#111419" }
            GradientStop { position: 0.3; color: "#41464f" }
            GradientStop { position: 0.55; color: "#171a20" }
            GradientStop { position: 0.8; color: "#333842" }
            GradientStop { position: 1; color: "#101216" }
        }

        Repeater {
            model: 7
            Rectangle {
                required property int index
                anchors.centerIn: parent
                width: parent.width * (0.47 + index * 0.08)
                height: width
                radius: width / 2
                color: "transparent"
                border.color: "#16ffffff"
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: parent.width * 0.37
            height: width
            radius: width / 2
            color: palette.highlight
            Rectangle {
                anchors.centerIn: parent
                width: parent.width * 0.15
                height: width
                radius: width / 2
                color: palette.base
            }
        }
    }
}
