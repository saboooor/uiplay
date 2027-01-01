import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts

ApplicationWindow {
    id: root
    width: 900
    height: 650
    minimumWidth: compact ? Math.max(416, miniPlayer.implicitWidth + 32) : 680
    minimumHeight: compact ? Math.max(144, miniPlayer.implicitHeight + 32) : 480
    visible: true
    title: qsTr("UiPlay")
    property bool compact: false
    property size fullSize: Qt.size(900, 650)
    property int fullVisibility: Window.Windowed
    readonly property bool dialogOpen: settingsDialog.visible || terminalDialog.visible
    onDialogOpenChanged: if (dialogOpen && compact) toggleMiniPlayer()
    onCompactChanged: {
        // Space must not activate the button in the view we just hid.
        if (!dialogOpen)
            (compact ? miniPlayer : mainPage).forceActiveFocus()
    }
    onVisibilityChanged: {
        if (root.visibility === Window.Maximized || root.visibility === Window.FullScreen)
            compact = false
    }

    // Wayland can send the normal window size after showNormal() returns.
    // Fall back only when the window manager restores without a resize.
    Timer {
        id: restoreWait
        interval: 1000
        onTriggered: root.enterMiniPlayer()
    }
    onWidthChanged: if (restoreWait.running) Qt.callLater(enterMiniPlayer)
    onHeightChanged: if (restoreWait.running) Qt.callLater(enterMiniPlayer)

    function enterMiniPlayer() {
        restoreWait.stop()
        if (compact || dialogOpen || visibility !== Window.Windowed)
            return
        fullSize = Qt.size(width, height)
        compact = true
        width = Math.max(460, minimumWidth)
        height = minimumHeight
    }

    function restoreVisibility() {
        frameSwapped.disconnect(restoreVisibility)
        if (!compact && visibility === Window.Windowed)
            visibility = fullVisibility
    }

    function toggleMiniPlayer() {
        if (compact) {
            compact = false
            width = fullSize.width
            height = fullSize.height
            // Commit the normal dimensions before maximizing again.
            if (fullVisibility === Window.Maximized || fullVisibility === Window.FullScreen)
                frameSwapped.connect(restoreVisibility)
        } else {
            fullVisibility = visibility
            if (visibility === Window.Windowed)
                enterMiniPlayer()
            else {
                restoreWait.start()
                showNormal()
            }
        }
    }

    Shortcut {
        id: miniShortcut
        sequence: "Ctrl+M"
        autoRepeat: false
        enabled: !root.dialogOpen
        onActivated: root.toggleMiniPlayer()
    }

    readonly property bool portraitLayout: width < height
    readonly property real bassLevel: Math.max(
        appController.visualizerLevels[0] || 0,
        appController.visualizerLevels[1] || 0,
        appController.visualizerLevels[2] || 0)
    property bool devicePanelOpen: false
    onDevicePanelOpenChanged: Qt.callLater(mainPage.revealPanel)
    palette.highlight: appController.accentColor

    // A media-key client can ask to see this window again. Restoring it
    // should preserve both the previous window mode and any open dialog.
    property int restoreVisibility: Window.Windowed
    onVisibilityChanged: {
        if (visibility === Window.Windowed || visibility === Window.Maximized || visibility === Window.FullScreen)
            restoreVisibility = visibility
    }
    Connections {
        target: appController
        function onRaiseRequested() {
            if (!root.visible || root.visibility === Window.Minimized)
                root.visibility = root.restoreVisibility
            root.raise()
            root.requestActivate()
        }
    }

    // Song and device names can contain literal markup.
    component MetadataLabel: Label {
        textFormat: Text.PlainText
    }

    component PlaybackVisualizer: Item {
        implicitWidth: 150
        implicitHeight: 38

        Row {
            anchors.fill: parent
            spacing: 5

            Repeater {
                model: 12
                Rectangle {
                    id: visualizerBar
                    required property int index
                    width: 7
                    height: parent.height * (0.08 + 0.92 * (appController.visualizerLevels[index] || 0))
                    anchors.bottom: parent.bottom
                    radius: width / 2
                    color: root.palette.highlight
                    opacity: 0.55 + (index % 4) * 0.1

                    Behavior on height {
                        NumberAnimation { duration: 35; easing.type: Easing.OutCubic }
                    }
                }
            }
        }
    }

    background: Item {
        clip: true

        Item {
            id: outerBlurLayer
            anchors.fill: parent
            opacity: 0.54
            visible: appController.albumArt !== ""
            layer.enabled: visible
            layer.smooth: true
            layer.effect: MultiEffect {
                blurEnabled: true
                blur: 1.0
                blurMax: 72
            }

            Item {
                id: blendedArtwork
                anchors.fill: parent
                anchors.margins: -Math.max(root.width, root.height) * 0.16
                scale: 1.08
                layer.enabled: outerBlurLayer.visible
                layer.smooth: true
                layer.effect: MultiEffect {
                    blurEnabled: true
                    blur: 1.0
                    blurMax: 96
                    saturation: 1.14
                    contrast: 0.04
                }

                Image {
                    id: backgroundArtworkSource
                    anchors.fill: parent
                    source: appController.albumArt
                    fillMode: Image.PreserveAspectCrop
                    sourceSize.width: 640
                    sourceSize.height: 640
                    visible: false
                }

                ShaderEffect {
                    anchors.fill: parent
                    property variant source: backgroundArtworkSource
                    property real time: 0.0
                    property real bass: root.bassLevel
                    fragmentShader: "qrc:/shaders/blended_background.frag.qsb"

                    Behavior on bass {
                        NumberAnimation { duration: 55; easing.type: Easing.OutCubic }
                    }

                    NumberAnimation on time {
                        from: 0.0
                        to: 100.0
                        duration: 240000
                        loops: Animation.Infinite
                        running: outerBlurLayer.visible
                    }
                }

            }
        }

        Rectangle {
            anchors.fill: parent
            visible: appController.albumArt !== ""
            opacity: 0.20
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop {
                    position: 0.0
                    color: Qt.rgba(appController.accentColor.r, appController.accentColor.g,
                                   appController.accentColor.b, 0.9)
                }
                GradientStop { position: 0.48; color: "transparent" }
                GradientStop {
                    position: 1.0
                    color: Qt.rgba(root.palette.window.r, root.palette.window.g,
                                   root.palette.window.b, 0.8)
                }
            }
        }

        Rectangle {
            anchors.fill: parent
            color: root.palette.window
            opacity: appController.albumArt === "" ? 1.0 : 0.58
        }
    }

    ToolButton {
        objectName: "showMiniPlayer"
        z: 1
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 8
        visible: !root.compact
        text: qsTr("Mini player")
        icon.name: "view-restore"
        onClicked: root.toggleMiniPlayer()
        ToolTip.text: qsTr("Mini player (%1)").arg(miniShortcut.nativeText)
        ToolTip.visible: hovered
    }

    RowLayout {
        id: miniPlayer
        visible: root.compact
        anchors.centerIn: parent
        width: Math.min(600, parent.width - 32)
        spacing: 16
        readonly property bool hasTrack: appController.title !== ""

        Rectangle {
            Layout.preferredWidth: 108
            Layout.preferredHeight: 108
            color: root.palette.base
            radius: 12
            Label {
                anchors.centerIn: parent
                visible: thumbnail.status !== Image.Ready
                text: "◉"
                color: palette.highlight
                font.pixelSize: 44
            }
            Image {
                id: thumbnail
                anchors.fill: parent
                source: miniPlayer.visible && miniPlayer.hasTrack ? appController.albumArt : ""
                sourceSize: Qt.size(216, 216)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3
            Label {
                objectName: "miniTitle"
                text: miniPlayer.hasTrack ? appController.title : appController.receiverName
                textFormat: Text.PlainText
                font.bold: true
                font.pixelSize: 17
                maximumLineCount: 1
                elide: Text.ElideRight
                Layout.preferredWidth: 1
                Layout.fillWidth: true
            }
            Label {
                text: miniPlayer.hasTrack ? (appController.artist || appController.album)
                      : appController.running ? qsTr("Ready for AirPlay") : qsTr("Receiver stopped")
                textFormat: Text.PlainText
                maximumLineCount: 1
                elide: Text.ElideRight
                opacity: 0.75
                Layout.preferredWidth: 1
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                RowLayout { id: miniControls; visible: miniPlayer.hasTrack }
                Item { Layout.fillWidth: true }
                ToolButton {
                    objectName: "expandPlayer"
                    text: qsTr("Expand")
                    onClicked: root.toggleMiniPlayer()
                    ToolTip.text: qsTr("Full player (%1)").arg(miniShortcut.nativeText)
                    ToolTip.visible: hovered
                }
            }
        }
    }

    ProgressBar {
        visible: root.compact && miniPlayer.hasTrack && appController.lengthSeconds > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        to: Math.max(1, appController.lengthSeconds)
        value: appController.progressSeconds
    }

    Flickable {
        id: mainPage
        visible: !root.compact
        objectName: "playerViewport"
        anchors.fill: parent
        anchors.margins: 32
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        contentWidth: width
        contentHeight: Math.max(height, contentSurface.y + contentSurface.height + panelHeight + 20)
        readonly property real panelHeight: root.devicePanelOpen ? deviceSurface.height + 12 : 0
        onContentHeightChanged: if (root.devicePanelOpen && !moving) Qt.callLater(revealPanel)
        ScrollBar.vertical: ScrollBar {}

        function revealPanel() {
            // Show the full panel if it fits, or its heading and first devices.
            contentY = root.devicePanelOpen
                ? Math.min(contentHeight - height, contentSurface.y + deviceSurface.y - 20)
                : 0
        }

        Rectangle {
            id: contentSurface
            readonly property real topSpace: playbackVisualizer.visible ? playbackVisualizer.height + 32 : 20
            readonly property real availableHeight: mainPage.height - topSpace - 20
            readonly property real landscapeHeight: Math.max(48, Math.min(availableHeight, 430))
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(topSpace, (mainPage.height - height - mainPage.panelHeight) / 2)
            width: Math.min(parent.width - 40, 850)
            height: Math.max(contentLayout.implicitHeight + 48,
                             root.portraitLayout ? 310 : landscapeHeight)
            radius: 22
            color: Qt.rgba(root.palette.window.r, root.palette.window.g, root.palette.window.b, 0.38)
            border.color: Qt.rgba(root.palette.mid.r, root.palette.mid.g, root.palette.mid.b, 0.28)
            border.width: 1

            ToolButton {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 12
                visible: !root.devicePanelOpen
                icon.name: "go-down"
                text: qsTr("Show devices and settings")
                display: AbstractButton.IconOnly
                onClicked: root.devicePanelOpen = true
                ToolTip.text: text
                ToolTip.visible: hovered
            }
        }

        PlaybackVisualizer {
            id: playbackVisualizer
            objectName: "playbackVisualizer"
            anchors.horizontalCenter: contentSurface.horizontalCenter
            anchors.bottom: contentSurface.top
            anchors.bottomMargin: 12
            visible: appController.visualizerEnabled && appController.title !== ""
            z: contentSurface.z + 1
        }

        ColumnLayout {
            id: contentLayout
            anchors.centerIn: contentSurface
            width: contentSurface.width - 48
            spacing: 24

            ColumnLayout {
                visible: appController.title === ""
                Layout.alignment: Qt.AlignHCenter
                spacing: 8
                Label { text: "◉"; font.pixelSize: 72; color: palette.highlight; Layout.alignment: Qt.AlignHCenter }
                Label { text: qsTr("UiPlay"); font.bold: true; font.pixelSize: 36; Layout.alignment: Qt.AlignHCenter }
                Label { text: qsTr("Ready for AirPlay"); opacity: 0.7; font.pixelSize: 18; Layout.alignment: Qt.AlignHCenter }
                Label {
                    text: appController.running ? qsTr("Receiver is running") : qsTr("Receiver is not running")
                    color: appController.running ? palette.highlight : palette.brightText
                    Layout.alignment: Qt.AlignHCenter
                }
            }

            GridLayout {
                id: trackLayout
                visible: appController.title !== ""
                columns: root.portraitLayout ? 1 : 2
                columnSpacing: 32
                rowSpacing: 20
                Layout.fillWidth: true

                Item {
                    readonly property real artExtent: root.portraitLayout
                        ? Math.min(contentLayout.width, Math.max(160, contentSurface.availableHeight
                                   - trackDetails.implicitHeight - trackLayout.rowSpacing - 48))
                        : Math.min(contentLayout.width / 2, contentSurface.landscapeHeight - 48)
                    Image {
                        id: coverSource
                        anchors.fill: parent
                        source: appController.albumArt
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        cache: true
                    }
                    ShaderEffectSource {
                        id: coverTexture
                        anchors.fill: parent
                        sourceItem: coverSource
                        hideSource: true
                        live: true
                    }
                    ShaderEffect {
                        anchors.fill: parent
                        property variant source: coverTexture
                        property real cornerRadius: 24 / Math.max(1, width)
                        fragmentShader: "qrc:/shaders/rounded_cover.frag.qsb"
                    }
                    Layout.preferredWidth: artExtent
                    Layout.preferredHeight: artExtent
                    Layout.alignment: Qt.AlignHCenter | Qt.AlignVCenter
                }
                ColumnLayout {
                    id: trackDetails
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    MetadataLabel {
                        objectName: "trackTitle"
                        text: appController.title
                        font.bold: true
                        font.pixelSize: 28
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    MetadataLabel {
                        text: appController.artist
                        opacity: 0.8
                        font.pixelSize: 22
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    MetadataLabel {
                        text: [appController.album, appController.genre].filter(value => value !== "").join(" · ")
                        opacity: 0.65
                        font.pixelSize: 16
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    ProgressBar {
                        from: 0
                        to: Math.max(1, appController.lengthSeconds)
                        value: appController.progressSeconds
                        Layout.fillWidth: true
                        Layout.topMargin: 16
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: appController.progressText; opacity: 0.65 }
                        Item { Layout.fillWidth: true }
                        Label { text: appController.lengthText; opacity: 0.65 }
                    }
                    RowLayout {
                        id: fullControls
                        Layout.alignment: Qt.AlignHCenter
                    }
                    RowLayout {
                        // Keep one set of transport buttons and move it between the two layouts.
                        objectName: "playbackButtons"
                        parent: root.compact ? miniControls : fullControls
                        Layout.alignment: Qt.AlignHCenter
                        ToolButton {
                            icon.name: "media-skip-backward"
                            icon.width: 28
                            icon.height: 28
                            implicitWidth: 54
                            implicitHeight: 54
                            text: qsTr("Previous")
                            display: AbstractButton.IconOnly
                            onClicked: appController.playbackControl("previous")
                            ToolTip.text: text
                            ToolTip.visible: hovered
                        }
                        ToolButton {
                            icon.name: appController.playing ? "media-playback-pause" : "media-playback-start"
                            icon.width: 34
                            icon.height: 34
                            implicitWidth: 64
                            implicitHeight: 64
                            text: appController.playing ? qsTr("Pause") : qsTr("Play")
                            display: AbstractButton.IconOnly
                            onClicked: appController.playbackControl("playpause")
                            ToolTip.text: text
                            ToolTip.visible: hovered
                        }
                        ToolButton {
                            icon.name: "media-skip-forward"
                            icon.width: 28
                            icon.height: 28
                            implicitWidth: 54
                            implicitHeight: 54
                            text: qsTr("Next")
                            display: AbstractButton.IconOnly
                            onClicked: appController.playbackControl("next")
                            ToolTip.text: text
                            ToolTip.visible: hovered
                        }
                    }
                    Label {
                        text: appController.playing ? qsTr("Playing") : qsTr("Paused")
                        color: appController.playing ? palette.highlight : palette.mid
                        font.bold: true
                        font.pixelSize: 11
                        Layout.alignment: Qt.AlignHCenter
                    }
                }
            }

            Rectangle {
                id: deviceSurface
                objectName: "devicePanel"
                parent: contentSurface
                x: 0
                y: contentSurface.height + 12
                width: contentSurface.width
                visible: root.devicePanelOpen
                implicitHeight: deviceLayout.implicitHeight + 28
                radius: 18
                color: Qt.rgba(root.palette.window.r, root.palette.window.g, root.palette.window.b, 0.58)
                border.color: Qt.rgba(root.palette.mid.r, root.palette.mid.g, root.palette.mid.b, 0.28)
                ColumnLayout {
                    id: deviceLayout
                    anchors.fill: parent
                    anchors.margins: 14
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: qsTr("AirPlay devices")
                            font.bold: true
                            font.pixelSize: 15
                            Layout.fillWidth: true
                        }
                        Label {
                            text: appController.devices.length === 0
                                  ? qsTr("Waiting")
                                  : qsTr("%1 known").arg(appController.devices.length)
                            opacity: 0.55
                            font.pixelSize: 12
                        }
                        ToolButton {
                            icon.name: "go-up"
                            text: qsTr("Hide device panel")
                            display: AbstractButton.IconOnly
                            onClicked: root.devicePanelOpen = false
                            ToolTip.text: text
                            ToolTip.visible: hovered
                        }
                    }

                    Repeater {
                        model: appController.devices
                        delegate: Rectangle {
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: deviceRow.implicitHeight + 20
                            radius: 12
                            color: Qt.rgba(root.palette.window.r, root.palette.window.g,
                                           root.palette.window.b, 0.72)
                            border.color: Qt.rgba(root.palette.mid.r, root.palette.mid.g,
                                                 root.palette.mid.b, 0.22)

                            RowLayout {
                                id: deviceRow
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 10

                                Rectangle {
                                    width: 34
                                    height: 34
                                    radius: 10
                                    color: Qt.rgba(root.palette.highlight.r, root.palette.highlight.g,
                                                   root.palette.highlight.b, modelData.connected ? 0.18 : 0.08)
                                    Label {
                                        anchors.centerIn: parent
                                        text: "◉"
                                        color: modelData.connected ? root.palette.highlight : root.palette.mid
                                        font.pixelSize: 17
                                    }
                                }

                                ColumnLayout {
                                    spacing: 2
                                    Layout.fillWidth: true
                                    MetadataLabel {
                                        text: modelData.name || qsTr("AirPlay device")
                                        font.bold: true
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    MetadataLabel {
                                        text: [modelData.format || "", modelData.userAgent || ""]
                                              .filter(value => value !== "").join(" · ")
                                        visible: text !== ""
                                        opacity: 0.58
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    MetadataLabel {
                                        text: modelData.deviceId
                                        visible: text !== ""
                                        opacity: 0.42
                                        font.pixelSize: 10
                                        elide: Text.ElideMiddle
                                        Layout.fillWidth: true
                                    }
                                }

                                Rectangle {
                                    implicitWidth: connectionLabel.implicitWidth + 16
                                    implicitHeight: 24
                                    radius: 12
                                    color: Qt.rgba(root.palette.highlight.r, root.palette.highlight.g,
                                                   root.palette.highlight.b, modelData.connected ? 0.16 : 0.06)
                                    Label {
                                        id: connectionLabel
                                        anchors.centerIn: parent
                                        text: modelData.connected ? qsTr("Connected") : qsTr("Offline")
                                        color: modelData.connected ? root.palette.highlight : root.palette.mid
                                        font.pixelSize: 11
                                        font.bold: true
                                    }
                                }

                                ToolButton {
                                    visible: !modelData.connected
                                    icon.name: "edit-delete"
                                    text: qsTr("Forget device")
                                    display: AbstractButton.IconOnly
                                    onClicked: appController.forgetDevice(modelData.deviceId)
                                    ToolTip.text: text
                                    ToolTip.visible: hovered
                                }
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: appController.running ? qsTr("Receiver active") : qsTr("Receiver stopped")
                            opacity: 0.52
                            font.pixelSize: 11
                            Layout.fillWidth: true
                        }
                        ToolButton {
                            icon.name: "utilities-terminal"
                            text: qsTr("Terminal")
                            display: AbstractButton.IconOnly
                            onClicked: terminalDialog.open()
                            ToolTip.text: text
                            ToolTip.visible: hovered
                        }
                        ToolButton {
                            icon.name: "settings-configure"
                            text: qsTr("Settings")
                            display: AbstractButton.IconOnly
                            onClicked: settingsDialog.open()
                            ToolTip.text: text
                            ToolTip.visible: hovered
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: settingsDialog
        objectName: "settingsDialog"
        title: qsTr("Settings")
        anchors.centerIn: parent
        width: Math.min(520, root.width - 48)
        height: Math.min(implicitHeight, root.height - 32)
        modal: true
        focus: true
        onOpened: receiverNameField.forceActiveFocus()
        readonly property string provider: providerBox.currentIndex === 0 ? "shairport" : "uxplay"
        readonly property bool needsRestart: !appController.running
            || receiverNameField.text.trim() !== appController.receiverName
            || provider !== appController.provider

        onAboutToShow: {
            receiverNameField.text = appController.receiverName
            providerBox.currentIndex = appController.provider === "shairport" ? 0 : 1
            visualizerSwitch.checked = appController.visualizerEnabled
            discordSwitch.checked = appController.discordEnabled
            uploadSwitch.checked = appController.artworkUploadsEnabled
            settingsError.text = ""
            settingsScroll.contentY = 0
        }
        background: Rectangle {
            radius: 16
            color: root.palette.window
            border.color: root.palette.mid
        }
        contentItem: ColumnLayout {
            spacing: 8
            Flickable {
                id: settingsScroll
                objectName: "settingsScroll"
                clip: true
                Layout.fillWidth: true
                Layout.fillHeight: true
                implicitHeight: settingsFields.implicitHeight
                contentHeight: settingsFields.implicitHeight
                contentWidth: width
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { id: settingsBar }

                function reveal(control, hint) {
                    if (!control.activeFocus)
                        return
                    const y = control.mapToItem(settingsFields, 0, 0).y
                    const last = hint && control.focusReason === Qt.TabFocusReason ? hint : control
                    const bottom = last.mapToItem(settingsFields, 0, last.height).y
                    if (y < contentY)
                        contentY = y
                    else if (bottom > contentY + height)
                        contentY = Math.min(y, bottom - height)
                }

                ColumnLayout {
                    id: settingsFields
                    width: settingsScroll.width - settingsBar.width - 4
                    spacing: 6
                    Label { text: qsTr("AirPlay receiver name") }
                    TextField {
                        id: receiverNameField
                        objectName: "receiverName"
                        placeholderText: qsTr("Receiver name")
                        Accessible.name: qsTr("AirPlay receiver name")
                        Layout.fillWidth: true
                        onActiveFocusChanged: settingsScroll.reveal(this)
                    }
                    Label { text: qsTr("Provider"); Layout.topMargin: 6 }
                    ComboBox {
                        id: providerBox
                        objectName: "receiverProvider"
                        model: [qsTr("Shairport Sync (recommended)"), qsTr("UxPlay")]
                        Accessible.name: qsTr("Provider")
                        Layout.fillWidth: true
                        onActiveFocusChanged: settingsScroll.reveal(this)
                    }

                    Label { text: qsTr("Playback and sharing"); font.bold: true; Layout.topMargin: 10 }
                    CheckBox {
                        id: visualizerSwitch
                        objectName: "visualizerEnabled"
                        text: qsTr("Animate using desktop audio")
                        Accessible.description: visualizerHint.text
                        onActiveFocusChanged: settingsScroll.reveal(this, visualizerHint)
                    }
                    Label {
                        id: visualizerHint
                        text: qsTr("During playback, this includes sound from other apps. Audio stays on this device.")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                        Layout.leftMargin: 24
                    }
                    CheckBox {
                        id: discordSwitch
                        objectName: "discordEnabled"
                        text: qsTr("Show the current track on Discord")
                        onActiveFocusChanged: settingsScroll.reveal(this)
                    }
                    CheckBox {
                        id: uploadSwitch
                        objectName: "artworkUploadsEnabled"
                        text: qsTr("Upload new cover art")
                        Accessible.description: uploadHint.text
                        onActiveFocusChanged: settingsScroll.reveal(this, uploadHint)
                    }
                    Label {
                        id: uploadHint
                        text: qsTr("Sends cover images and the sender’s device ID to UiPlay’s CDN, even when Discord is off.")
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                        Layout.leftMargin: 24
                    }
                }
            }
            Label {
                id: settingsError
                objectName: "settingsError"
                visible: text !== ""
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
        }
        footer: DialogButtonBox {
            standardButtons: DialogButtonBox.Cancel
            Button {
                objectName: "saveSettings"
                text: settingsDialog.needsRestart ? qsTr("Save and restart receiver") : qsTr("Save")
                icon.name: "document-save"
                enabled: receiverNameField.text.trim() !== ""
                DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
                onClicked: {
                    settingsError.text = appController.applyPreferences(
                        receiverNameField.text, settingsDialog.provider, visualizerSwitch.checked,
                        discordSwitch.checked, uploadSwitch.checked)
                    if (settingsError.text === "")
                        settingsDialog.accept()
                }
            }
        }
    }

    Dialog {
        id: terminalDialog
        property string displayedLogs: ""

        onVisibleChanged: {
            if (visible)
                displayedLogs = appController.logs
            else
                logRefresh.stop()
        }

        // A receiver can produce many lines in one read. Lay out the latest
        // snapshot at most once per interval while the terminal is visible.
        Connections {
            target: appController
            enabled: terminalDialog.visible
            function onLogsChanged() {
                if (!logRefresh.running)
                    logRefresh.start()
            }
        }
        Timer {
            id: logRefresh
            interval: 50
            onTriggered: terminalDialog.displayedLogs = appController.logs
        }

        title: qsTr("Receiver terminal")
        anchors.centerIn: parent
        width: Math.min(780, root.width - 48)
        height: Math.min(520, root.height - 48)
        modal: true
        standardButtons: Dialog.Close
        background: Rectangle {
            radius: 16
            color: root.palette.window
            border.color: root.palette.mid
        }
        ScrollView {
            anchors.fill: parent
            TextArea {
                text: terminalDialog.displayedLogs
                textFormat: TextEdit.PlainText
                font.family: "monospace"
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.NoWrap
            }
        }
    }
}
