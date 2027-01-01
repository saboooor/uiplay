import QtQuick
import QtTest
import "../qml"

TestCase {
    name: "RecentTracks"
    when: windowShown
    width: 480
    height: 720
    visible: true

    RecentTracks {
        id: history
        width: parent.width
        running: true
        trackTitle: ""
        trackArtist: ""
    }

    function cleanup() {
        history.running = false
        history.trackTitle = ""
        history.trackArtist = ""
        history.running = true
    }

    function test_metadataOrder() {
        history.trackArtist = "First artist"
        history.trackTitle = "<b>First</b>"
        history.trackArtist = "Second artist"
        history.trackTitle = "Second"
        history.trackTitle = "Second"
        history.trackArtist = "Updated"
        compare(history.count, 2)
        verify(waitForPolish(history))
        mouseClick(findChild(history, "showRecentTracks"))
        tryCompare(findChild(history, "recentTrack0"), "text", "Second — Updated")
        compare(findChild(history, "recentTrack1").text, "<b>First</b> — First artist")
        mouseClick(findChild(history, "clearRecentTracks"))
        history.trackArtist = "Late update"
        compare(history.count, 0)
        verify(!history.visible)
        history.trackTitle = "Next"
        compare(history.count, 1)
    }

    function test_sessionLimit() {
        for (let i = 0; i < 12; ++i)
            history.trackTitle = "Song " + i
        compare(history.count, 10)
        verify(waitForPolish(history))
        mouseClick(findChild(history, "showRecentTracks"))
        compare(findChild(history, "recentTrack0").text, "Song 11")
        compare(findChild(history, "recentTrack9").text, "Song 2")
        history.running = false
        compare(history.count, 0)
        verify(!history.visible)
    }
}
