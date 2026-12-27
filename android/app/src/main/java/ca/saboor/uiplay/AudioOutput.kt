package ca.saboor.uiplay

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import ca.saboor.uiplay.bindings.ReceiverInterface
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive

internal val audioAttributes: AudioAttributes = AudioAttributes.Builder()
    .setUsage(AudioAttributes.USAGE_MEDIA)
    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
    .build()

// The shared core already applies sender gain. This volume is local to UiPlay.
internal suspend fun playPcm(receiver: ReceiverInterface, volume: () -> Float) {
    val rate = 44100
    val channels = AudioFormat.CHANNEL_OUT_STEREO
    val encoding = AudioFormat.ENCODING_PCM_16BIT
    val minimum = AudioTrack.getMinBufferSize(rate, channels, encoding)
    check(minimum > 0)
    val format = AudioFormat.Builder()
        .setSampleRate(rate)
        .setChannelMask(channels)
        .setEncoding(encoding)
        .build()
    val track = AudioTrack.Builder()
        .setAudioAttributes(audioAttributes)
        .setAudioFormat(format)
        .setTransferMode(AudioTrack.MODE_STREAM)
        .setBufferSizeInBytes(maxOf(minimum, 4096 * 4))
        .build()
    try {
        check(track.state == AudioTrack.STATE_INITIALIZED)
        var gain = volume()
        track.setVolume(gain)
        track.play()
        while (currentCoroutineContext().isActive) {
            val level = volume()
            if (level != gain) {
                gain = level
                track.setVolume(level)
            }
            val bytes = receiver.readPcm(1024u)
            if (bytes.isEmpty()) delay(4)
            var offset = 0
            while (offset < bytes.size && currentCoroutineContext().isActive) {
                val written = track.write(bytes, offset, bytes.size - offset, AudioTrack.WRITE_NON_BLOCKING)
                check(written >= 0)
                if (written == 0) delay(4)
                offset += written
            }
        }
    } finally {
        // A new audio revision must never play samples from the old stream.
        try {
            if (track.state == AudioTrack.STATE_INITIALIZED) {
                track.pause()
                track.flush()
            }
        } finally {
            track.release()
        }
    }
}
