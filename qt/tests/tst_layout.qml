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
        readonly property int progressSeconds: 18
        property int lengthSeconds: 60
        readonly property string progressText: "0:18"
        readonly property string lengthText: "1:00"
        readonly property string remainingText: "0:42"
        readonly property var visualizerLevels: []
        readonly property color accentColor: "blue"
        readonly property string receiverName: "UiPlay"
        readonly property string provider: "shairport"
        readonly property string logs: ""
    }

    Main { id: player }

    function cleanup() {
        player.devicePanelOpen = false
    }

    function test_panel_data() {
        return [
            { tag: "idle", width: 680, height: 480, playing: false, devices: 0 },
            { tag: "playing", width: 680, height: 480, playing: true, devices: 1 },
            { tag: "unknown duration", width: 680, height: 480, playing: true, devices: 1, unknown: true },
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
        appController.lengthSeconds = data.unknown ? 0 : 60
        appController.devices = Array.from({ length: data.devices }, (_, i) => ({
            name: "Test device", deviceId: String(i), connected: false
        }))
        tryCompare(viewport, "height", data.height - 64)
        tryCompare(viewport, "contentHeight", viewport.height)
        if (data.playing) {
            const duration = findChild(player, "trackDuration")
            const progress = findChild(player, "trackProgress")
            compare(progress.visible, !data.unknown)
            compare(duration.enabled, !data.unknown)
            if (data.unknown) {
                compare(duration.text, "Duration unknown")
                appController.lengthSeconds = 60
                verify(progress.visible)
            }
            compare(duration.text, appController.lengthText)
            // Track and duration changes can move the button on the next layout pass.
            verify(waitForPolish(player))
            mouseClick(duration)
            compare(duration.text, "−0:42")
            verify(waitForPolish(player))
            mouseClick(duration)
            compare(duration.text, appController.lengthText)
        }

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
