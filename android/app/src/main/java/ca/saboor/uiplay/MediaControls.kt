package ca.saboor.uiplay

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.media.MediaMetadata
import android.media.session.MediaSession
import android.media.session.PlaybackState
import ca.saboor.uiplay.bindings.Playback
import ca.saboor.uiplay.bindings.Transport

internal const val NOTIFICATION_ID = 31
private const val CHANNEL = "receiver"

internal class MediaControls(
    private val context: Context,
    send: (Transport) -> Unit,
    stop: () -> Unit,
) {
    private val manager = context.getSystemService(NotificationManager::class.java)
    private val session = MediaSession(context, "UiPlay")
    private val open = PendingIntent.getActivity(
        context, 0, Intent(context, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE,
    )
    private val close = PendingIntent.getService(
        context, 0, Intent(context, ReceiverService::class.java).setAction(ReceiverService.STOP),
        PendingIntent.FLAG_IMMUTABLE,
    )

    init {
        manager.createNotificationChannel(
            NotificationChannel(CHANNEL, context.getString(R.string.channel), NotificationManager.IMPORTANCE_LOW),
        )
        session.setSessionActivity(open)
        session.setCallback(object : MediaSession.Callback() {
            override fun onPlay() {
                if (session.controller.playbackState?.state != PlaybackState.STATE_PLAYING) send(Transport.TOGGLE)
            }

            override fun onPause() {
                if (session.controller.playbackState?.state == PlaybackState.STATE_PLAYING) send(Transport.TOGGLE)
            }

            override fun onSkipToPrevious() = send(Transport.PREVIOUS)
            override fun onSkipToNext() = send(Transport.NEXT)
            override fun onStop() = stop()
        })
    }

    fun notification(state: PlayerState): Notification {
        val view = state.snapshot
        val title = when {
            view == null -> context.getString(R.string.starting)
            !state.connected -> context.getString(R.string.listening)
            else -> view.title.ifBlank { context.getString(R.string.stream) }
        }
        return Notification.Builder(context, CHANNEL)
            .setSmallIcon(R.drawable.ic_receiver)
            .setContentTitle(title)
            .setContentText(if (state.connected) view?.artist else view?.name)
            .setContentIntent(open)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .addAction(Notification.Action.Builder(null, context.getString(R.string.stop), close).build())
            .apply {
                if (state.connected) {
                    setStyle(Notification.MediaStyle().setMediaSession(session.sessionToken))
                    setLargeIcon(state.artwork)
                }
            }
            .build()
    }

    fun update(previous: PlayerState, state: PlayerState) {
        val old = previous.snapshot
        val view = state.snapshot ?: return
        if (old == view) return
        val playing = view.playback == Playback.PLAYING
        val changed = old == null || old.playback != view.playback || old.title != view.title ||
            old.artist != view.artist || old.album != view.album || old.durationMs != view.durationMs ||
            old.artworkRevision != view.artworkRevision || old.canControl != view.canControl
        if (changed) {
            session.isActive = state.connected
            session.setMetadata(if (state.connected) {
                MediaMetadata.Builder()
                    .putString(MediaMetadata.METADATA_KEY_TITLE, view.title.ifBlank { context.getString(R.string.stream) })
                    .putString(MediaMetadata.METADATA_KEY_ARTIST, view.artist)
                    .putString(MediaMetadata.METADATA_KEY_ALBUM, view.album)
                    .putLong(MediaMetadata.METADATA_KEY_DURATION, view.durationMs.toLong())
                    .apply { state.artwork?.let { putBitmap(MediaMetadata.METADATA_KEY_ALBUM_ART, it) } }
                    .build()
            } else null)
            // Notification permission is optional for playback. startForeground
            // still posts the required service notification on every start.
            if (manager.areNotificationsEnabled()) manager.notify(NOTIFICATION_ID, notification(state))
        }
        if (!changed && old.positionMs / 1000u == view.positionMs / 1000u) return
        val actions = if (view.canControl) {
            PlaybackState.ACTION_PLAY_PAUSE or PlaybackState.ACTION_SKIP_TO_PREVIOUS or
                PlaybackState.ACTION_SKIP_TO_NEXT or if (playing) PlaybackState.ACTION_PAUSE else PlaybackState.ACTION_PLAY
        } else 0L
        val playback = when (view.playback) {
            Playback.PLAYING -> PlaybackState.STATE_PLAYING
            Playback.PAUSED -> PlaybackState.STATE_PAUSED
            Playback.CONNECTED -> PlaybackState.STATE_BUFFERING
            else -> PlaybackState.STATE_STOPPED
        }
        session.setPlaybackState(
            PlaybackState.Builder()
                .setActions(actions or PlaybackState.ACTION_STOP)
                .setState(playback, view.positionMs.toLong(), if (playing) 1f else 0f)
                .build(),
        )
    }

    fun release() = session.release()
}
