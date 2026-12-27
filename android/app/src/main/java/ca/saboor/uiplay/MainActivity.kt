package ca.saboor.uiplay

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.FilledIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.rememberSliderState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.core.content.edit
import androidx.core.net.toUri
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import ca.saboor.uiplay.bindings.Playback
import ca.saboor.uiplay.bindings.Transport
import kotlin.math.roundToInt

private val colors = darkColorScheme(
    primary = Color(0xFFD3A3FF),
    onPrimary = Color(0xFF290D41),
    background = Color(0xFF100E14),
    surface = Color(0xFF1C1920),
    onSurface = Color(0xFFFAFAFA),
)

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val systemBars = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT)
        enableEdgeToEdge(statusBarStyle = systemBars, navigationBarStyle = systemBars)
        setContent {
            MaterialTheme(colorScheme = colors) {
                ReceiverScreen()
            }
        }
    }
}

@Composable
private fun ReceiverScreen() {
    val context = LocalContext.current
    val prefs = remember(context) { context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE) }
    val state by ReceiverService.state.collectAsStateWithLifecycle()
    val defaultName = stringResource(R.string.app_name)
    var name by rememberSaveable { mutableStateOf(prefs.getString(NAME, null) ?: defaultName) }
    var error by rememberSaveable { mutableStateOf<Int?>(null) }

    fun start() {
        if (!context.hasNetworkAccess()) {
            error = R.string.network_required
            return
        }
        name = name.trim()
        prefs.edit { putString(NAME, name) }
        error = null
        try {
            context.startForegroundService(Intent(context, ReceiverService::class.java).setAction(ReceiverService.START))
        } catch (_: RuntimeException) {
            error = R.string.start_error
        }
    }

    val permissions = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        // Denying optional notifications should not prevent local playback.
        start()
    }

    Box(
        Modifier.fillMaxSize().background(
            Brush.verticalGradient(listOf(Color(0xFF30213D), colors.background, Color(0xFF09090B))),
        ).safeDrawingPadding().imePadding(),
        contentAlignment = Alignment.Center,
    ) {
        Column(
            Modifier.widthIn(max = 480.dp).fillMaxWidth().fillMaxHeight()
                .verticalScroll(rememberScrollState()).padding(28.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(18.dp, Alignment.CenterVertically),
        ) {
            val view = state.snapshot
            if (state.connected) {
                NowPlaying(state)
            } else {
                Icon(painterResource(R.drawable.ic_receiver), null, Modifier.size(104.dp), colors.primary)
                Text(
                    stringResource(when {
                        !state.active -> R.string.app_name
                        view == null -> R.string.starting
                        else -> R.string.listening
                    }),
                    color = Color(0xFFEDD5FF),
                    style = MaterialTheme.typography.headlineLarge,
                    fontWeight = FontWeight.Bold,
                    textAlign = TextAlign.Center,
                )
                if (!state.active) {
                    Detail(stringResource(R.string.intro))
                    val valid = validName(name)
                    OutlinedTextField(
                        value = name,
                        onValueChange = { name = it },
                        label = { Text(stringResource(R.string.name)) },
                        singleLine = true,
                        modifier = Modifier.fillMaxWidth(),
                        isError = !valid,
                        shape = RoundedCornerShape(20.dp),
                    )
                    if (!valid) Detail(stringResource(R.string.invalid_name), colors.error)
                    Button(
                        onClick = {
                            val request = buildList {
                                if (Build.VERSION.SDK_INT >= 37 && !context.hasNetworkAccess()) {
                                    add(Manifest.permission.ACCESS_LOCAL_NETWORK)
                                }
                                if (Build.VERSION.SDK_INT >= 33 && context.checkSelfPermission(
                                        Manifest.permission.POST_NOTIFICATIONS,
                                    ) != PackageManager.PERMISSION_GRANTED) {
                                    add(Manifest.permission.POST_NOTIFICATIONS)
                                }
                            }
                            if (request.isEmpty()) start() else permissions.launch(request.toTypedArray())
                        },
                        enabled = valid,
                        modifier = Modifier.heightIn(min = 52.dp),
                    ) { Text(stringResource(R.string.start)) }
                    Detail(stringResource(R.string.trusted))
                } else if (view != null) {
                    Detail(stringResource(R.string.select, view.name))
                    Detail(stringResource(R.string.listening_port, view.port.toInt()), Color(0xFF99EDCF))
                }
            }
            if (state.active) {
                OutlinedButton(onClick = { context.stopService(Intent(context, ReceiverService::class.java)) }) {
                    Text(stringResource(R.string.stop))
                }
            }
            (error ?: state.message)?.let { message ->
                Detail(stringResource(message), colors.error)
                if (message == R.string.network_required) {
                    TextButton(onClick = {
                        context.startActivity(
                            Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, "package:${context.packageName}".toUri()),
                        )
                    }) { Text(stringResource(R.string.permissions)) }
                }
            }
            view?.error?.let { Detail(it, colors.error) }
        }
    }
}

@Composable
private fun Detail(text: String, color: Color = colors.onSurfaceVariant) {
    Text(text, textAlign = TextAlign.Center, color = color, maxLines = 3, overflow = TextOverflow.Ellipsis)
}

@Composable
private fun NowPlaying(state: PlayerState) {
    val context = LocalContext.current
    val view = state.snapshot ?: return
    val playing = view.playback == Playback.PLAYING
    val art = state.artwork
    val shape = RoundedCornerShape(26.dp)
    Box(
        Modifier.widthIn(max = 276.dp).fillMaxWidth().aspectRatio(1f).clip(shape).background(colors.surface),
        contentAlignment = Alignment.Center,
    ) {
        if (art == null) {
            Icon(painterResource(R.drawable.ic_receiver), null, Modifier.size(104.dp), colors.primary)
        } else {
            Image(art.asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
        }
    }
    Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(4.dp)) {
        val fallback = if (view.playback == Playback.CONNECTED) R.string.connecting else R.string.stream
        Text(
            view.title.ifBlank { stringResource(fallback) },
            color = colors.onSurface, style = MaterialTheme.typography.headlineSmall,
            fontWeight = FontWeight.Bold, textAlign = TextAlign.Center,
            maxLines = 2, overflow = TextOverflow.Ellipsis,
        )
        if (view.artist.isNotEmpty()) Detail(view.artist)
        if (view.album.isNotEmpty()) Detail(view.album)
        if (view.playback == Playback.PAUSED) Detail(stringResource(R.string.paused), colors.primary)
    }
    if (view.durationMs > 0uL) {
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            LinearProgressIndicator(
                progress = { (view.positionMs.toFloat() / view.durationMs.toFloat()).coerceIn(0f, 1f) },
                modifier = Modifier.fillMaxWidth(),
            )
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                Detail(elapsed(view.positionMs))
                Detail(elapsed(view.durationMs))
            }
        }
    }
    if (view.canControl) {
        fun send(command: Transport) {
            context.startService(Intent(context, ReceiverService::class.java).setAction(command.name))
        }
        Row(horizontalArrangement = Arrangement.spacedBy(18.dp), verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = { send(Transport.PREVIOUS) }, enabled = !state.sending) {
                Icon(painterResource(android.R.drawable.ic_media_previous), stringResource(R.string.previous), tint = colors.onSurface)
            }
            FilledIconButton(
                onClick = { send(Transport.TOGGLE) }, enabled = !state.sending,
                modifier = Modifier.size(60.dp),
            ) {
                Icon(
                    painterResource(if (playing) android.R.drawable.ic_media_pause else android.R.drawable.ic_media_play),
                    stringResource(R.string.toggle),
                )
            }
            IconButton(onClick = { send(Transport.NEXT) }, enabled = !state.sending) {
                Icon(painterResource(android.R.drawable.ic_media_next), stringResource(R.string.next), tint = colors.onSurface)
            }
        }
    } else Detail(stringResource(R.string.source_controls))

    val gain = rememberSliderState(ReceiverService.volume)
    val label = stringResource(R.string.volume)
    Column {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
            Detail(label)
            Detail("${(gain.value * 100).roundToInt()}%")
        }
        Slider(
            state = gain,
            onValueChange = {
                gain.value = it
                ReceiverService.volume = it
            },
            onValueChangeFinished = {
                context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE).edit { putFloat(VOLUME, gain.value) }
            },
            modifier = Modifier.semantics { contentDescription = label },
        )
    }
}
