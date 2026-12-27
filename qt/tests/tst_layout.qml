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
        readonly property string logs: ""
    }

    Main { id: player }
    function test_miniPlayer() {
        player.requestActivate()
        tryCompare(player, "active", true)
        const controls = findChild(player, "playbackButtons")
        const full = controls.parent
        player.width = 730
        player.height = 530
        appController.title = "Long title " + "x".repeat(200)
        verify(waitForPolish(player))
        mouseClick(findChild(player, "showMiniPlayer"))
        tryCompare(player, "compact", true)
        tryVerify(() => player.width < 680 && player.height < 220)
        verify(waitForPolish(player))
        const title = findChild(player, "miniTitle")
        compare(title.textFormat, Text.PlainText)
        verify(title.truncated)
        verify(controls.visible && controls.parent !== full)
        const expand = findChild(player, "expandPlayer")
        verify(controls.mapToItem(expand, controls.width, 0).x <= 0)
        appController.title = ""
        tryCompare(controls, "visible", false)
        compare(title.text, appController.receiverName)
        keyClick(Qt.Key_Space)
        compare(player.compact, true)
        verify(waitForPolish(player))
        mouseClick(expand)
        tryCompare(player, "compact", false)
        tryCompare(player, "width", 730)
        tryCompare(player, "height", 530)
        compare(controls.parent, full)
        keyClick(Qt.Key_Space)
        compare(player.compact, false)
    }

    function test_miniPlayerRestoresWindow() {
        for (const state of [Window.Maximized, Window.FullScreen]) {
            player.width = 710
            player.height = 514
            player.visibility = state
            tryCompare(player, "visibility", state)
            player.toggleMiniPlayer()
            tryCompare(player, "compact", true)
            tryVerify(() => player.width < 680 && player.height < 220)
            player.toggleMiniPlayer()
            tryCompare(player, "visibility", state)
            player.showNormal()
            tryCompare(player, "visibility", Window.Windowed)
            tryCompare(player, "width", 710)
            tryCompare(player, "height", 514)
        }
    }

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
