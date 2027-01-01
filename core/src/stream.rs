use crate::{FRAME_BYTES, MAX_READ_FRAMES, Playback, SAMPLE_RATE, Snapshot};
use parking_lot::Mutex;
use shairplay::{AudioFormat, AudioHandler, AudioSession, RemoteControl, TrackMetadata};
use std::{
    collections::VecDeque,
    sync::{
        Arc,
        atomic::{AtomicU64, Ordering},
    },
    time::{Duration, Instant},
};

const BUFFER_FRAMES: usize = SAMPLE_RATE as usize / 4;
const MAX_ARTWORK: usize = 4 * 1024 * 1024;
const PAUSE_AFTER: Duration = Duration::from_millis(850);

fn revision() -> u64 {
    static NEXT: AtomicU64 = AtomicU64::new(1);
    NEXT.fetch_add(1, Ordering::Relaxed)
}

fn text(value: &Option<String>) -> String {
    value
        .as_deref()
        .unwrap_or_default()
        .trim()
        .chars()
        .filter(|c| !c.is_control())
        .take(512)
        .collect()
}

#[derive(Default)]
struct State {
    view: Snapshot,
    art: Arc<[u8]>,
    remote: Option<Arc<dyn RemoteControl>>,
    frames: VecDeque<[u8; FRAME_BYTES]>,
    last_audio: Option<Instant>,
    position: u64,
    gain: f32,
    session: u64,
}

impl State {
    fn flush(&mut self) {
        self.frames.clear();
        self.view.audio_revision = revision();
        self.last_audio = None;
    }

    fn set_art(&mut self, art: Arc<[u8]>) {
        self.view.artwork_revision = if art.is_empty() { 0 } else { revision() };
        self.art = art;
    }
}

pub(super) struct Stream(Arc<Mutex<State>>);

impl Stream {
    pub fn new(name: String) -> Self {
        Self(Arc::new(Mutex::new(State {
            view: Snapshot {
                name,
                playback: Playback::Listening,
                ..Snapshot::default()
            },
            gain: 1.0,
            frames: VecDeque::with_capacity(BUFFER_FRAMES),
            ..State::default()
        })))
    }

    pub fn listening(&self, port: u16, device_id: String) {
        let mut state = self.0.lock();
        state.view.port = port;
        state.view.device_id = device_id;
    }

    pub fn snapshot(&self) -> Snapshot {
        let state = self.0.lock();
        let mut view = state.view.clone();
        view.can_control = state.remote.is_some();
        if state
            .last_audio
            .is_some_and(|when| when.elapsed() >= PAUSE_AFTER)
        {
            view.playback = Playback::Paused;
        }
        view.position_ms = state.position * 1000 / u64::from(SAMPLE_RATE);
        if view.duration_ms != 0 {
            view.position_ms = view.position_ms.min(view.duration_ms);
        }
        view
    }

    pub fn remote(&self) -> Option<Arc<dyn RemoteControl>> {
        self.0.lock().remote.clone()
    }

    pub fn artwork(&self, revision: u64) -> Vec<u8> {
        let state = self.0.lock();
        if state.view.artwork_revision != revision {
            return vec![];
        }
        let art = state.art.clone();
        drop(state);
        art.to_vec()
    }

    pub fn read_into(&self, dest: &mut [u8]) -> usize {
        let Some(mut state) = self.0.try_lock() else {
            return 0;
        };
        let count = (dest.len() / FRAME_BYTES)
            .min(MAX_READ_FRAMES)
            .min(state.frames.len());
        let (first, second) = state.frames.as_slices();
        let n = count.min(first.len());
        dest[..n * FRAME_BYTES].copy_from_slice(first[..n].as_flattened());
        dest[n * FRAME_BYTES..count * FRAME_BYTES]
            .copy_from_slice(second[..count - n].as_flattened());
        state.frames.drain(..count);
        count * FRAME_BYTES
    }
}

impl AudioHandler for Stream {
    fn audio_init(&self, format: AudioFormat) -> Box<dyn AudioSession> {
        let mut state = self.0.lock();
        state.flush();
        state.session = revision();
        state.view.playback = Playback::Connected;
        let supported = format.sample_rate == SAMPLE_RATE && matches!(format.channels, 1 | 2);
        state.view.error = (!supported).then(|| "Use a 44.1 kHz mono or stereo source.".into());
        Box::new(Session {
            state: self.0.clone(),
            id: state.session,
            channels: if supported {
                format.channels as usize
            } else {
                0
            },
        })
    }

    fn on_volume(&self, db: f32) {
        if db.is_finite() {
            self.0.lock().gain = if db <= -144.0 {
                0.0
            } else {
                10f32.powf(db.min(0.0) / 20.0)
            };
        }
    }

    fn on_metadata(&self, metadata: &TrackMetadata) {
        let mut state = self.0.lock();
        let title = text(&metadata.title);
        let artist = text(&metadata.artist);
        let album = text(&metadata.album);
        if !state.view.title.is_empty()
            && (title != state.view.title || artist != state.view.artist)
        {
            state.position = 0;
            state.view.duration_ms = 0;
            state.set_art(Arc::default());
        }
        state.view.title = title;
        state.view.artist = artist;
        state.view.album = album;
        if let Some(duration) = metadata.duration_ms {
            state.view.duration_ms = duration.into();
        }
    }

    fn on_coverart(&self, bytes: &[u8]) {
        // Bound both encoded and decoded sizes before any UI decodes the image.
        let art = if bytes.len() <= MAX_ARTWORK
            && imagesize::blob_size(bytes).is_ok_and(|size| {
                (1..=3072).contains(&size.width) && (1..=3072).contains(&size.height)
            }) {
            Arc::from(bytes)
        } else {
            Arc::default()
        };
        self.0.lock().set_art(art);
    }

    fn on_progress(&self, start: u32, current: u32, end: u32) {
        // RTP timestamps wrap every ~27 hours. Negative pre-roll is common.
        let position = current.wrapping_sub(start) as i32;
        let duration = end.wrapping_sub(start) as i32;
        let mut state = self.0.lock();
        state.position = position.max(0) as u64;
        if duration > 0 {
            state.view.duration_ms = duration as u64 * 1000 / u64::from(SAMPLE_RATE);
        }
    }

    fn on_remote_control(&self, remote: Arc<dyn RemoteControl>) {
        self.0.lock().remote = Some(remote);
    }

    fn on_client_disconnected(&self, _: &str) {
        let mut state = self.0.lock();
        state.flush();
        state.session = 0;
        state.gain = 1.0;
        state.remote = None;
        state.art = Arc::default();
        state.position = 0;
        state.view = Snapshot {
            playback: Playback::Listening,
            name: std::mem::take(&mut state.view.name),
            port: state.view.port,
            device_id: std::mem::take(&mut state.view.device_id),
            audio_revision: state.view.audio_revision,
            error: state.view.error.take(),
            ..Snapshot::default()
        };
    }

    fn on_error(&self, _: &shairplay::ShairplayError) {
        // Never forward raw network payloads into platform logs or notifications.
        self.0.lock().view.error =
            Some("Could not play the stream. Try a classic AirPlay audio source.".into());
    }
}

struct Session {
    state: Arc<Mutex<State>>,
    id: u64,
    channels: usize,
}

impl AudioSession for Session {
    fn audio_process(&mut self, samples: &[f32]) {
        if self.channels == 0 || samples.len() < self.channels {
            return;
        }
        let mut state = self.state.lock();
        if self.id != state.session {
            return;
        }
        let count = samples.len() / self.channels;
        let keep = count.min(BUFFER_FRAMES);
        let discard = (state.frames.len() + keep).saturating_sub(BUFFER_FRAMES);
        state.frames.drain(..discard);
        let gain = state.gain * 32768.0;
        for frame in samples.chunks_exact(self.channels).skip(count - keep) {
            let [a, b] = ((frame[0] * gain) as i16).to_le_bytes();
            let [c, d] = ((frame[self.channels - 1] * gain) as i16).to_le_bytes();
            state.frames.push_back([a, b, c, d]);
        }
        state.position += count as u64;
        state.last_audio = Some(Instant::now());
        state.view.playback = Playback::Playing;
        state.view.error = None;
    }

    fn audio_flush(&mut self) {
        let mut state = self.state.lock();
        if self.id == state.session {
            state.flush();
            state.view.playback = Playback::Paused;
        }
    }
}
