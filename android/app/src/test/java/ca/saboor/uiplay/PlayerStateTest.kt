package ca.saboor.uiplay

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class PlayerStateTest {
    @Test
    fun receiverNameUsesTheDnsLabelByteLimit() {
        assertFalse(validName("   "))
        assertFalse(validName("Study\nRoom"))
        assertFalse(validName("🎧".repeat(13)))
        assertTrue(validName("  ${"🎧".repeat(12)}AB  "))
        assertTrue(validName("Living Room"))
    }

    @Test
    fun elapsedTimeSupportsLongTracks() {
        assertEquals("0:00", elapsed(999uL))
        assertEquals("1:02", elapsed(62_300uL))
        assertEquals("1:02:03", elapsed(3_723_400uL))
    }
}
