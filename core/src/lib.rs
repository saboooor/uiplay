//! UiPlay's platform-neutral receiver. Platform apps own sound output and UI.

mod desktop;
mod stream;

use parking_lot::Mutex;
use serde::Serialize;
use shairplay::{Ap1Encryption, BindConfig, RaopServer, RemoteCommand};
use std::sync::Arc;
use stream::Stream;
use tokio::runtime::{Builder, Runtime};

uniffi::setup_scaffolding!();

pub const SAMPLE_RATE: u32 = 44_100;
pub const FRAME_BYTES: usize = 4;
pub const MAX_READ_FRAMES: usize = 4096;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, uniffi::Enum)]
#[serde(rename_all = "snake_case")]
pub enum Playback {
    #[default]
    Stopped,
    Listening,
    Connected,
    Playing,
    Paused,
}

#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, uniffi::Record)]
pub struct Snapshot {
    pub playback: Playback,
    pub name: String,
    pub port: u16,
    pub device_id: String,
    pub title: String,
    pub artist: String,
    pub album: String,
    pub position_ms: u64,
    pub duration_ms: u64,
    pub artwork_revision: u64,
    pub audio_revision: u64,
    pub can_control: bool,
    pub error: Option<String>,
}

#[derive(Clone, Copy, Debug, uniffi::Enum)]
pub enum Transport {
    Previous,
    Toggle,
    Next,
}

#[derive(Debug, thiserror::Error, uniffi::Error)]
pub enum ReceiverError {
    #[error("Use a receiver name of 1–50 UTF-8 bytes without control characters.")]
    InvalidName,
    #[error("The receiver is already running.")]
    AlreadyRunning,
    #[error("Could not start the receiver. {reason}")]
    Start { reason: String },
    #[error("The sender did not provide playback controls.")]
    NoRemote,
    #[error("The sender did not accept the playback command.")]
    CommandFailed,
}

impl ReceiverError {
    fn start(error: impl std::fmt::Display) -> Self {
        Self::Start {
            reason: error.to_string(),
        }
    }
}

// Each start owns a fresh runtime and callback target. A late packet from a
// previous connection can never be queued on a restarted receiver.
struct Running {
    runtime: Runtime,
    server: RaopServer,
    stream: Arc<Stream>,
}

impl Drop for Running {
    fn drop(&mut self) {
        self.runtime.block_on(self.server.stop());
    }
}

#[derive(Default, uniffi::Object)]
pub struct Receiver {
    running: Mutex<Option<Running>>,
}

#[uniffi::export]
impl Receiver {
    #[uniffi::constructor]
    pub fn new() -> Arc<Self> {
        Arc::new(Self::default())
    }

    /// Start listening on the LAN. Run this and stop/control off the UI thread.
    /// Pass an empty device ID on first use. Save the ID returned in the snapshot.
    pub fn start(&self, name: String, device_id: String) -> Result<u16, ReceiverError> {
        self.start_on(&name, &device_id, BindConfig::default())
    }

    pub fn stop(&self) {
        *self.running.lock() = None;
    }

    pub fn snapshot(&self) -> Snapshot {
        self.running
            .lock()
            .as_ref()
            .map(|r| r.stream.snapshot())
            .unwrap_or_default()
    }

    /// Only returns the image when the revision still matches the snapshot.
    pub fn artwork(&self, revision: u64) -> Vec<u8> {
        self.running
            .lock()
            .as_ref()
            .map(|r| r.stream.artwork(revision))
            .unwrap_or_default()
    }

    /// Interleaved, signed 16-bit little-endian stereo at 44.1 kHz.
    /// A short read means the native output should wait or supply silence.
    pub fn read_pcm(&self, max_frames: u32) -> Vec<u8> {
        let capacity = MAX_READ_FRAMES.min(max_frames as usize) * FRAME_BYTES;
        let mut bytes = vec![0; capacity];
        let count = self.read_into(&mut bytes);
        bytes.truncate(count);
        bytes
    }

    pub fn control(&self, command: Transport) -> Result<(), ReceiverError> {
        let remote = self
            .running
            .lock()
            .as_ref()
            .and_then(|r| r.stream.remote())
            .ok_or(ReceiverError::NoRemote)?;
        // Classic DACP maps both Play and Pause to a single play/pause toggle.
        remote
            .send_command(match command {
                Transport::Previous => RemoteCommand::PreviousTrack,
                Transport::Toggle => RemoteCommand::Play,
                Transport::Next => RemoteCommand::NextTrack,
            })
            .map_err(|_| ReceiverError::CommandFailed)
    }
}

impl Receiver {
    /// Non-blocking read for desktop audio callbacks. Never emits partial frames.
    pub fn read_into(&self, bytes: &mut [u8]) -> usize {
        let Some(running) = self.running.try_lock() else {
            return 0;
        };
        running.as_ref().map_or(0, |r| r.stream.read_into(bytes))
    }

    fn start_on(
        &self,
        name: &str,
        device_id: &str,
        bind: BindConfig,
    ) -> Result<u16, ReceiverError> {
        let name = name.trim();
        // The DNS-SD instance label also contains twelve hex digits and '@'.
        if name.is_empty() || name.len() > 50 || name.chars().any(char::is_control) {
            return Err(ReceiverError::InvalidName);
        }
        let mut running = self.running.lock();
        if running.is_some() {
            return Err(ReceiverError::AlreadyRunning);
        }
        let runtime = Builder::new_multi_thread()
            .worker_threads(2)
            .enable_all()
            .build()
            .map_err(ReceiverError::start)?;
        let stream = Arc::new(Stream::new(name.to_owned()));
        let mut builder = RaopServer::builder();
        // Only accept a locally administered unicast ID. Never use a hardware MAC.
        let mut id = [0u8; 6];
        if hex::decode_to_slice(device_id, &mut id).is_ok() && id[0] & 3 == 2 {
            builder = builder.hwaddr(id);
        }
        let server = builder
            .advertise_encryption([Ap1Encryption::None, Ap1Encryption::Rsa])
            .name(name)
            .max_clients(1)
            .bind(bind)
            .build(stream.clone())
            .map_err(ReceiverError::start)?;
        let mut next = Running {
            runtime,
            server,
            stream,
        };
        next.runtime
            .block_on(next.server.start())
            .map_err(ReceiverError::start)?;
        let info = next.server.service_info();
        let port = info.port;
        let id = info.raop_name.split('@').next().unwrap_or_default();
        next.stream.listening(port, id.to_owned());
        *running = Some(next);
        Ok(port)
    }
}

#[cfg(test)]
mod tests;
