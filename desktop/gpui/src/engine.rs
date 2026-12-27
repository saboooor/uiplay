//! A single owner serializes receiver and sound device transitions. GPUI only
//! receives the latest snapshot, even when its window has been minimized.

use crate::{output::Output, settings::Settings};
use gpui::RenderImage;
use std::{
    io::Cursor,
    path::PathBuf,
    sync::{
        Arc,
        atomic::{AtomicU8, Ordering},
        mpsc,
    },
    thread,
    time::Duration,
};
use uiplay_core::{Playback, Receiver, Snapshot};

pub enum Request {
    Start,
    Stop,
    Save(Settings),
    Close,
}

#[derive(Clone, Default)]
pub struct State {
    pub snapshot: Snapshot,
    pub artwork: Option<Arc<RenderImage>>,
    pub tint: Option<u32>,
    pub message: Option<String>,
    pub completed: u64,
}

pub struct Engine {
    sender: mpsc::Sender<Request>,
    thread: Option<thread::JoinHandle<()>>,
    pub volume: Arc<AtomicU8>,
    pub receiver: Arc<Receiver>,
}

impl Engine {
    pub fn launch(
        settings: Settings,
        path: Option<PathBuf>,
    ) -> anyhow::Result<(Self, async_channel::Receiver<State>)> {
        let (sender, requests) = mpsc::channel();
        let (updates, events) = async_channel::bounded(1);
        let volume = Arc::new(AtomicU8::new(settings.volume));
        let gain = volume.clone();
        let receiver = Receiver::new();
        let worker = receiver.clone();
        let thread = thread::Builder::new()
            .name("UiPlay audio".into())
            .spawn(move || run(worker, settings, path, requests, updates, gain))?;
        Ok((
            Self {
                sender,
                thread: Some(thread),
                volume,
                receiver,
            },
            events,
        ))
    }

    pub fn send(&self, request: Request) -> Result<(), mpsc::SendError<Request>> {
        self.sender.send(request)
    }
}

impl Drop for Engine {
    fn drop(&mut self) {
        let _ = self.send(Request::Close);
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
    }
}

fn run(
    receiver: Arc<Receiver>,
    mut settings: Settings,
    path: Option<PathBuf>,
    requests: mpsc::Receiver<Request>,
    updates: async_channel::Sender<State>,
    volume: Arc<AtomicU8>,
) {
    let mut output: Option<Output> = None;
    let mut state = State::default();
    let mut art_id = 0;
    loop {
        let request = if state.snapshot.playback == Playback::Stopped {
            match requests.recv() {
                Ok(request) => Some(request),
                Err(_) => break,
            }
        } else {
            match requests.recv_timeout(Duration::from_millis(125)) {
                Ok(request) => Some(request),
                Err(mpsc::RecvTimeoutError::Timeout) => None,
                Err(mpsc::RecvTimeoutError::Disconnected) => break,
            }
        };
        let mut changed = request.is_some();
        if let Some(request) = request {
            state.completed += 1;
            state.message = None;
            let mut save = false;
            match request {
                Request::Start => {
                    match receiver.start(settings.name.clone(), settings.device_id.clone()) {
                        Ok(_) => {
                            settings.device_id = receiver.snapshot().device_id;
                            save = true;
                        }
                        Err(error) => state.message = Some(error.to_string()),
                    }
                }
                Request::Stop => receiver.stop(),
                Request::Close => break,
                Request::Save(mut updated) => {
                    updated.device_id = settings.device_id;
                    settings = updated;
                    volume.store(settings.volume, Ordering::Relaxed);
                    save = true;
                }
            }
            if save
                && path
                    .as_ref()
                    .is_none_or(|path| settings.save(path).is_err())
            {
                state.message = Some(
                    "Using these settings for this session. Could not save preferences.".into(),
                );
            }
        }

        let mut snap = receiver.snapshot();
        if snap.audio_revision != state.snapshot.audio_revision
            || snap.playback != Playback::Playing
        {
            output = None;
        }
        if snap.playback == Playback::Playing && output.is_none() {
            output = Output::open(receiver.clone(), volume.clone())
                .inspect_err(|err| eprintln!("Could not open audio output: {err}"))
                .ok();
        }
        if snap.playback == Playback::Playing && output.as_ref().is_none_or(Output::failed) {
            output = None;
            receiver.stop();
            snap = receiver.snapshot();
            state.message = Some(
                "Audio output unavailable. Check the default sound device and start again.".into(),
            );
            changed = true;
        }
        let revision = if settings.artwork {
            snap.artwork_revision
        } else {
            0
        };
        if revision != art_id {
            let art = (revision != 0)
                .then(|| receiver.artwork(revision))
                .and_then(decode);
            (state.artwork, state.tint) = art.unzip();
            art_id = revision;
        }
        if changed || state.snapshot != snap {
            state.snapshot = snap;
            if updates.force_send(state.clone()).is_err() {
                break;
            }
        }
    }
    drop(output);
    receiver.stop();
}

fn decode(data: Vec<u8>) -> Option<(Arc<RenderImage>, u32)> {
    let mut reader = image::ImageReader::new(Cursor::new(data))
        .with_guessed_format()
        .ok()?;
    if !matches!(
        reader.format(),
        Some(image::ImageFormat::Jpeg | image::ImageFormat::Png)
    ) {
        return None;
    }
    let mut limits = image::Limits::default();
    limits.max_image_width = Some(3072);
    limits.max_image_height = Some(3072);
    limits.max_alloc = Some(64 * 1024 * 1024);
    reader.limits(limits);
    let image = reader.decode().ok()?.thumbnail(768, 768);
    let [r, g, b] = image.thumbnail_exact(1, 1).to_rgb8().get_pixel(0, 0).0;
    let tint = u32::from_be_bytes([0, r, g, b]);
    let mut pixels = image.into_rgba8();
    // RenderImage expects the first frame in BGRA byte order.
    for pixel in pixels.pixels_mut() {
        pixel.0.swap(0, 2);
    }
    Some((
        Arc::new(RenderImage::new([image::Frame::new(pixels)])),
        tint,
    ))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn decode_accepts_png_and_rejects_unknown_data() {
        assert!(decode(b"bad data".to_vec()).is_none());
        let png = include_bytes!("../../../qt/packaging/ca.saboor.uiplay.png").to_vec();
        assert!(decode(png).is_some());
    }

    #[test]
    fn failed_start_can_be_followed_by_save_and_shutdown() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("prefs.json");
        let settings = Settings {
            name: " ".into(),
            ..Default::default()
        };
        let (engine, events) = Engine::launch(settings, Some(path.clone())).unwrap();
        engine.send(Request::Start).unwrap();
        let update = events.recv_blocking().unwrap();
        assert_eq!(update.snapshot.playback, Playback::Stopped);
        assert!(update.message.is_some());
        engine.send(Request::Save(Settings::default())).unwrap();
        assert_eq!(events.recv_blocking().unwrap().completed, 2);
        drop(engine);
        assert!(events.is_closed());
        assert_eq!(Settings::load(&path).unwrap(), Settings::default());
    }
}
