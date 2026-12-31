import QtQuick
import QtTest
import "../qml"

TestCase {
    name: "PlayerLayout"
    when: windowShown

    QtObject {
        id: appController
        property string title: ""
        property var devices: []
        readonly property string artist: "Artist"
        readonly property string album: "Album"
        readonly property string genre: ""
        readonly property string albumArt: ""
        readonly property bool playing: true
        readonly property bool running: true
        readonly property int progressSeconds: 0
        readonly property int lengthSeconds: 60
        readonly property string progressText: "0:00"
        readonly property string lengthText: "1:00"
        readonly property var visualizerLevels: []
        readonly property color accentColor: "blue"
        readonly property string receiverName: "UiPlay"
        readonly property string provider: "shairport"
        property string logs: ""
        function clearLogs() { logs = "" }
    }

    function test_terminal() {
        const dialog = findChild(player, "receiverTerminal")
        appController.logs = "First line"
        dialog.open()
        tryCompare(dialog, "displayedLogs", appController.logs)
        const pause = findChild(dialog.contentItem, "pauseUpdates")
        const clear = findChild(dialog.contentItem, "clearLogs")
        appController.logs += "\nSecond line"
        pause.checked = true
        wait(100)
        compare(dialog.displayedLogs, "First line")
        verify(!clear.enabled)
        pause.checked = false
        compare(dialog.displayedLogs, appController.logs)
        mouseClick(clear)
        tryCompare(dialog, "displayedLogs", "")
        verify(!clear.enabled)
        appController.logs = "Third line"
        tryCompare(dialog, "displayedLogs", appController.logs)
        pause.checked = true
        dialog.close()
        tryCompare(pause, "checked", false)
    }

    Main { id: player }

    function cleanup() {
        player.devicePanelOpen = false
    }

    function test_panel_data() {
        return [
            { tag: "idle", width: 680, height: 480, playing: false, devices: 0 },
            { tag: "playing", width: 680, height: 480, playing: true, devices: 1 },
            { tag: "portrait", width: 720, height: 780, playing: true, devices: 1 },
            { tag: "many devices", width: 900, height: 650, playing: true, devices: 12 }
        ]
    }

    function test_panel(data) {
        const viewport = findChild(player, "playerViewport")
        const panel = findChild(player, "devicePanel")
        player.width = data.width
        player.height = data.height
        appController.title = data.playing ? "Track name" : ""
        appController.devices = Array.from({ length: data.devices }, (_, i) => ({
            name: "Test device", deviceId: String(i), connected: false
        }))
        tryCompare(viewport, "height", data.height - 64)
        tryCompare(viewport, "contentHeight", viewport.height)
        player.devicePanelOpen = true
        tryVerify(() => panel.height > 50 + data.devices * 40)
        tryVerify(() => panel.mapToItem(viewport, 0, 0).y >= 0
                  && panel.mapToItem(viewport, 0, Math.min(panel.height, 50)).y <= viewport.height)
        if (panel.height > viewport.height)
            viewport.contentY = viewport.contentHeight - viewport.height
        tryVerify(() => panel.mapToItem(viewport, 0, panel.height).y <= viewport.height)
        player.devicePanelOpen = false
        tryCompare(viewport, "contentY", 0)
    }
}
