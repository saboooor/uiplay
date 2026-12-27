package ca.saboor.uiplay

import android.graphics.Bitmap
import ca.saboor.uiplay.bindings.Playback
import ca.saboor.uiplay.bindings.Snapshot

internal data class PlayerState(
    val active: Boolean = false,
    val snapshot: Snapshot? = null,
    val artwork: Bitmap? = null,
    val sending: Boolean = false,
    val message: Int? = null,
) {
    val connected: Boolean
        get() = when (snapshot?.playback) {
            Playback.CONNECTED, Playback.PLAYING, Playback.PAUSED -> true
            else -> false
        }
}

internal fun validName(text: String): Boolean {
    val name = text.trim()
    return name.encodeToByteArray().size in 1..50 && name.none { it.isISOControl() }
}

internal fun elapsed(millis: ULong): String {
    val seconds = (millis / 1000u).toLong()
    val minutes = seconds / 60
    val hours = minutes / 60
    val prefix = if (hours == 0L) minutes.toString() else "$hours:${(minutes % 60).toString().padStart(2, '0')}"
    return "$prefix:${(seconds % 60).toString().padStart(2, '0')}"
}

internal const val PREFERENCES = "receiver"
internal const val NAME = "name"
internal const val DEVICE_ID = "device_id"
internal const val VOLUME = "volume"
