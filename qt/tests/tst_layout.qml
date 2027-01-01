import QtQuick
import QtTest
import "../qml"

TestCase {
    name: "PlayerLayout"
    when: windowShown

    QtObject {
        id: appController
        signal raiseRequested()
        property string title: ""
        property var devices: []
        readonly property string artist: "Artist"
        readonly property string album: "Album"
        readonly property string genre: ""
        readonly property string albumArt: ""
        readonly property bool playing: true
        property bool running: true
        property bool visualizerEnabled: true
        property bool discordEnabled: true
        property bool artworkUploadsEnabled: true
        property string saveError: ""
        property int saves: 0
        function applyPreferences(name, selectedProvider, visualizer, discord, uploads) {
            saves++
            if (saveError !== "")
                return saveError
            receiverName = name.trim()
            provider = selectedProvider
            visualizerEnabled = visualizer
            discordEnabled = discord
            artworkUploadsEnabled = uploads
            return ""
        }
        readonly property int progressSeconds: 0
        readonly property int lengthSeconds: 60
        readonly property string progressText: "0:00"
        readonly property string lengthText: "1:00"
        readonly property var visualizerLevels: []
        readonly property color accentColor: "blue"
        property string receiverName: "UiPlay"
        property string provider: "shairport"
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
        findChild(player, "settingsDialog").close()
        appController.visualizerEnabled = true
        appController.discordEnabled = true
        appController.artworkUploadsEnabled = true
        appController.saveError = ""
        appController.saves = 0
        appController.running = true
    }

    function test_raisePlayer() {
        player.showMinimized()
        tryCompare(player, "visibility", Window.Minimized)
        appController.raiseRequested()
        tryCompare(player, "visibility", Window.Windowed, 500)
        player.showMaximized()
        tryCompare(player, "visibility", Window.Maximized)
        player.showMinimized()
        tryCompare(player, "visibility", Window.Minimized)
        appController.raiseRequested()
        tryCompare(player, "visibility", Window.Maximized, 500)
        player.showNormal()

        const dialog = findChild(player, "settingsDialog")
        dialog.open()
        tryCompare(dialog, "opened", true)
        const name = findChild(dialog, "receiverName")
        name.text = "Unsaved room"
        appController.raiseRequested()
        verify(dialog.opened)
        compare(name.text, "Unsaved room")
        compare(appController.saves, 0)
    }

    function test_settings_data() {
        return [
            { tag: "minimum", width: 680, height: 480 },
            { tag: "large text", width: 680, height: 480, large: true },
            { tag: "portrait", width: 720, height: 780 }
        ]
    }

    function test_settings(data) {
        player.requestActivate()
        player.font.pixelSize = data.large ? 19 : 13
        player.width = data.width
        player.height = data.height
        appController.title = "Track"
        const dialog = findChild(player, "settingsDialog")
        const bars = findChild(player, "playbackVisualizer")
        verify(bars.visible)
        dialog.open()
        tryCompare(dialog, "opened", true)
        const save = findChild(dialog, "saveSettings")
        const name = findChild(dialog, "receiverName")
        const provider = findChild(dialog, "receiverProvider")
        const visualizer = findChild(dialog, "visualizerEnabled")
        const discord = findChild(dialog, "discordEnabled")
        const upload = findChild(dialog, "artworkUploadsEnabled")
        const scroll = findChild(dialog, "settingsScroll")
        const error = findChild(dialog, "settingsError")
        tryCompare(name, "activeFocus", true)
        verify(dialog.height <= player.height && dialog.y >= 0)
        verify(scroll.height > 0 && scroll.width > 0)
        compare(save.text, "Save")
        verify(visualizer.checked && discord.checked && upload.checked)
        name.text = " "
        verify(!save.enabled)
        name.text = "Room"
        compare(save.text, "Save and restart receiver")
        name.text = " UiPlay "
        compare(save.text, "Save")
        provider.currentIndex = 1
        compare(save.text, "Save and restart receiver")
        provider.currentIndex = 0
        appController.running = false
        compare(save.text, "Save and restart receiver")
        appController.running = true

        visualizer.forceActiveFocus()
        mouseClick(visualizer)
        verify(!visualizer.checked)
        verify(bars.visible)
        dialog.reject()
        tryCompare(dialog, "visible", false)
        compare(appController.saves, 0)

        dialog.open()
        tryCompare(dialog, "opened", true)
        verify(visualizer.checked)
        visualizer.forceActiveFocus()
        mouseClick(visualizer)
        keyClick(Qt.Key_Tab)
        tryCompare(discord, "activeFocus", true)
        keyClick(Qt.Key_Tab)
        tryCompare(upload, "activeFocus", true)
        tryVerify(() => upload.mapToItem(scroll, 0, upload.height).y <= scroll.height + 1)
        verify(upload.mapToItem(scroll, 0, 0).y >= 0)
        mouseClick(upload)
        verify(!upload.checked)
        compare(save.text, "Save")
        appController.saveError = "Could not save settings"
        mouseClick(save)
        compare(error.text, appController.saveError)
        verify(dialog.visible && error.visible && save.visible)
        verify(appController.visualizerEnabled && appController.artworkUploadsEnabled)
        appController.saveError = ""
        mouseClick(save)
        tryCompare(dialog, "visible", false)
        compare(appController.saves, 2)
        verify(!bars.visible && appController.discordEnabled && !appController.artworkUploadsEnabled)

        dialog.open()
        tryCompare(dialog, "opened", true)
        verify(!visualizer.checked && discord.checked && !upload.checked)
        compare(error.text, "")
        dialog.reject()
    }

    function test_literalTrackTitle() {
        appController.title = "<b>Original mix</b> & friends"
        const title = findChild(player, "trackTitle")
        tryCompare(title, "visible", true)
        compare(title.textFormat, Text.PlainText)
        compare(title.text, appController.title)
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
