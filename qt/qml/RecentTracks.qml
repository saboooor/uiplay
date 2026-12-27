import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: history
    required property bool running
    required property string trackTitle
    required property string trackArtist
    readonly property int count: tracks.count
    visible: count > 0
    onVisibleChanged: if (!visible) toggle.checked = false
    onRunningChanged: if (!running) tracks.clear()

    ListModel { id: tracks }

    // A sender can report the new artist just before the new title. Let
    // those updates settle before changing an already displayed entry.
    onTrackArtistChanged: if (tracks.count && trackTitle) updateArtist.restart()
    Timer {
        id: updateArtist
        interval: 250
        onTriggered: if (tracks.count) tracks.setProperty(0, "artist", history.trackArtist.slice(0, 1024))
    }
    onTrackTitleChanged: {
        updateArtist.stop()
        if (!running || !trackTitle)
            return
        tracks.insert(0, { song: trackTitle.slice(0, 1024), artist: trackArtist.slice(0, 1024) })
        if (tracks.count > 10)
            tracks.remove(10)
    }

    RowLayout {
        Layout.fillWidth: true
        ToolButton {
            id: toggle
            objectName: "showRecentTracks"
            checkable: true
            icon.name: checked ? "go-up" : "go-down"
            text: qsTr("Recent tracks (%1)").arg(history.count)
        }
        Item { Layout.fillWidth: true }
        ToolButton {
            objectName: "clearRecentTracks"
            visible: toggle.checked
            text: qsTr("Clear history")
            onClicked: tracks.clear()
        }
    }

    Repeater {
        model: toggle.checked ? tracks : null
        RowLayout {
            id: row
            required property int index
            required property string song
            required property string artist
            Layout.fillWidth: true
            TextField {
                id: entry
                objectName: "recentTrack" + row.index
                readOnly: true
                selectByMouse: true
                autoScroll: activeFocus
                text: row.artist ? row.song + " — " + row.artist : row.song
                background: null
                Layout.fillWidth: true
                Layout.preferredWidth: 1
            }
            ToolButton {
                text: qsTr("Copy")
                Accessible.name: qsTr("Copy %1").arg(entry.text)
                onClicked: {
                    entry.selectAll()
                    entry.copy()
                    entry.deselect()
                    entry.cursorPosition = 0
                }
            }
        }
    }
}
