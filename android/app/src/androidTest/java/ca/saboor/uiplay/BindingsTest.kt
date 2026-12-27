package ca.saboor.uiplay

import android.graphics.Bitmap
import androidx.test.ext.junit.runners.AndroidJUnit4
import ca.saboor.uiplay.bindings.Playback
import ca.saboor.uiplay.bindings.Receiver
import ca.saboor.uiplay.bindings.ReceiverException
import ca.saboor.uiplay.bindings.Transport
import java.io.ByteArrayOutputStream
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class BindingsTest {
    @Test
    fun packagedNativeLibraryReturnsTypedErrorsWithoutOpeningANetworkListener() {
        Receiver().use { receiver ->
            assertEquals(Playback.STOPPED, receiver.snapshot().playback)
            assertTrue(receiver.readPcm(512u).isEmpty())
            assertTrue(receiver.artwork(0uL).isEmpty())
            val badName = runCatching { receiver.start(" ", "") }.exceptionOrNull()
            assertTrue(badName is ReceiverException.InvalidName)
            val command = runCatching { receiver.control(Transport.NEXT) }.exceptionOrNull()
            assertTrue(command is ReceiverException.NoRemote)
            receiver.stop()
            receiver.stop()
            assertEquals(Playback.STOPPED, receiver.snapshot().playback)
        }
    }

    @Test
    fun artworkIsBoundedBeforeDeliveryToTheMediaSession() {
        fun image(width: Int): ByteArray {
            val out = ByteArrayOutputStream()
            val bitmap = Bitmap.createBitmap(width, 200, Bitmap.Config.ARGB_8888)
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)
            bitmap.recycle()
            return out.toByteArray()
        }
        assertNull(decodeCover(byteArrayOf(1, 2, 3)))
        assertNull(decodeCover(image(3073)))
        val cover = requireNotNull(decodeCover(image(1280)))
        assertEquals(320, cover.width)
        assertEquals(50, cover.height)
    }
}
