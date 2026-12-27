package ca.saboor.uiplay

import android.Manifest
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.net.wifi.WifiManager
import android.os.Build
import androidx.core.content.ContextCompat
import androidx.core.content.edit
import ca.saboor.uiplay.bindings.Playback
import ca.saboor.uiplay.bindings.Receiver
import ca.saboor.uiplay.bindings.ReceiverException
import ca.saboor.uiplay.bindings.Transport
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.cancel
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

internal fun Context.hasNetworkAccess(): Boolean =
    Build.VERSION.SDK_INT < 37 ||
        checkSelfPermission(Manifest.permission.ACCESS_LOCAL_NETWORK) == PackageManager.PERMISSION_GRANTED

class ReceiverService : Service() {
    internal companion object {
        const val START = "ca.saboor.uiplay.START"
        const val STOP = "ca.saboor.uiplay.STOP"
        private val current = MutableStateFlow(PlayerState())
        val state = current.asStateFlow()
        @Volatile var volume = 1f
    }

    private val scope = MainScope()
    private var receiver: Receiver? = null
    private var multicast: WifiManager.MulticastLock? = null
    private lateinit var controls: MediaControls
    private val manager by lazy { getSystemService(AudioManager::class.java) }
    private var focused = false
    private var failure: Int? = null
    private val focus = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
        .setAudioAttributes(audioAttributes)
        .setOnAudioFocusChangeListener { change ->
            if (focused && (change == AudioManager.AUDIOFOCUS_LOSS ||
                    change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT)) {
                finish(R.string.focus_error)
            }
        }.build()
    private val unplugged = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            if (focused) finish(R.string.disconnected)
        }
    }

    override fun onCreate() {
        super.onCreate()
        controls = MediaControls(this, ::send) { finish() }
        ContextCompat.registerReceiver(
            this, unplugged, IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY),
            ContextCompat.RECEIVER_NOT_EXPORTED,
        )
    }

    override fun onBind(intent: Intent) = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (val action = intent?.action) {
            START -> if (!current.value.active) start()
            STOP -> finish()
            else -> {
                val command = Transport.entries.firstOrNull { it.name == action }
                if (command != null && current.value.active) send(command) else finish()
            }
        }
        return START_NOT_STICKY
    }

    private fun start() {
        current.value = PlayerState(active = true)
        try {
            startForeground(NOTIFICATION_ID, controls.notification(current.value))
            if (!hasNetworkAccess()) return finish(R.string.network_required)
            multicast = applicationContext.getSystemService(WifiManager::class.java)
                ?.createMulticastLock("UiPlay:discovery")?.apply { acquire() }
        } catch (_: RuntimeException) {
            return finish(R.string.start_error)
        }
        val prefs = getSharedPreferences(PREFERENCES, MODE_PRIVATE)
        val name = prefs.getString(NAME, null) ?: getString(R.string.app_name)
        volume = prefs.getFloat(VOLUME, 1f).coerceIn(0f, 1f)
        scope.launch {
            try {
                withContext(Dispatchers.IO) {
                    Receiver().use { native ->
                        try {
                            native.start(name, prefs.getString(DEVICE_ID, null).orEmpty())
                            val id = native.snapshot().deviceId
                            prefs.edit { putString(DEVICE_ID, id) }
                            listen(native)
                        } finally {
                            native.stop()
                        }
                    }
                }
            } catch (error: CancellationException) {
                throw error
            } catch (_: ReceiverException) {
                finish(R.string.start_error)
            } catch (_: LinkageError) {
                finish(R.string.start_error)
            } catch (_: RuntimeException) {
                finish(R.string.output_error)
            }
        }
    }

    private suspend fun listen(native: Receiver) = coroutineScope {
        // collectLatest joins the previous output before opening its replacement.
        val audio = MutableStateFlow<ULong?>(null)
        launch {
            audio.collectLatest { revision ->
                if (revision != null) playPcm(native) { volume }
            }
        }
        var artwork: Bitmap? = null
        var artRevision = 0uL
        while (isActive) {
            val view = native.snapshot()
            if (view.artworkRevision != artRevision) {
                artRevision = view.artworkRevision
                artwork = if (artRevision == 0uL) null else decodeCover(native.artwork(artRevision))
            }
            withContext(Dispatchers.Main.immediate) {
                receiver = native
                val playing = view.playback == Playback.PLAYING
                if (playing && !focused) {
                    focused = manager.requestAudioFocus(focus) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED
                    if (!focused) return@withContext finish(R.string.focus_error)
                }
                if (!playing) releaseFocus()
                audio.value = if (playing) view.audioRevision else null
                val previous = current.value
                val next = previous.copy(
                    snapshot = view,
                    artwork = artwork,
                    message = previous.message.takeIf { previous.snapshot?.audioRevision == view.audioRevision },
                )
                controls.update(previous, next)
                current.value = next
            }
            delay(125)
        }
    }

    private fun send(command: Transport) {
        val native = receiver ?: return
        val state = current.value
        if (state.snapshot?.canControl != true || state.sending) return
        current.value = state.copy(sending = true, message = null)
        scope.launch {
            try {
                withContext(Dispatchers.IO) { native.control(command) }
            } catch (_: ReceiverException) {
                current.update { view ->
                    if (view.snapshot?.audioRevision == state.snapshot.audioRevision) {
                        view.copy(message = R.string.control_error)
                    } else view
                }
            } finally {
                if (isActive) current.update { it.copy(sending = false) }
            }
        }
    }

    private fun finish(message: Int? = null) {
        failure = message
        stopSelf()
    }

    private fun releaseFocus() {
        if (focused) {
            focused = false
            manager.abandonAudioFocusRequest(focus)
        }
    }

    override fun onDestroy() {
        scope.cancel()
        receiver = null
        releaseFocus()
        unregisterReceiver(unplugged)
        multicast?.let { if (it.isHeld) it.release() }
        controls.release()
        stopForeground(STOP_FOREGROUND_REMOVE)
        current.value = PlayerState(message = failure)
        super.onDestroy()
    }
}

internal fun decodeCover(bytes: ByteArray): Bitmap? {
    val options = BitmapFactory.Options().apply {
        inJustDecodeBounds = true
        inSampleSize = 1
    }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options)
    if (options.outWidth !in 1..3072 || options.outHeight !in 1..3072) return null
    options.inJustDecodeBounds = false
    // Keep art small enough for both the UI and system media session.
    while (maxOf(options.outWidth, options.outHeight) / options.inSampleSize > 480) {
        options.inSampleSize *= 2
    }
    return BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options)
}
