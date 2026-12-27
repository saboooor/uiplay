use rodio::{ChannelCount, DeviceSinkBuilder, MixerDeviceSink, SampleRate, Source};
use std::{
    sync::{
        Arc,
        atomic::{AtomicBool, AtomicU8, Ordering},
    },
    time::Duration,
};
use uiplay_core::{FRAME_BYTES, Receiver, SAMPLE_RATE};

pub struct Output {
    _device: MixerDeviceSink,
    failed: Arc<AtomicBool>,
}

impl Output {
    pub fn open(receiver: Arc<Receiver>, volume: Arc<AtomicU8>) -> anyhow::Result<Self> {
        let failed = Arc::new(AtomicBool::new(false));
        let on_failure = failed.clone();
        let mut device = DeviceSinkBuilder::from_default_device()?
            .with_error_callback(move |_| on_failure.store(true, Ordering::Release))
            .open_sink_or_fallback()?;
        device.log_on_drop(false);
        // The mixer adapts the fixed receiver format to the device's native
        // channel count and sample rate, including 48 kHz Windows outputs.
        device.mixer().add(Feed::new(receiver, volume));
        Ok(Self {
            _device: device,
            failed,
        })
    }

    pub fn failed(&self) -> bool {
        self.failed.load(Ordering::Acquire)
    }
}

struct Feed {
    receiver: Arc<Receiver>,
    volume: Arc<AtomicU8>,
    bytes: [u8; 256 * FRAME_BYTES],
    offset: usize,
    available: usize,
    gain: f32,
}

impl Feed {
    fn new(receiver: Arc<Receiver>, volume: Arc<AtomicU8>) -> Self {
        Self {
            receiver,
            volume,
            bytes: [0; 256 * FRAME_BYTES],
            offset: 0,
            available: 0,
            gain: 0.,
        }
    }
}

impl Iterator for Feed {
    type Item = f32;

    fn next(&mut self) -> Option<f32> {
        if self.offset == self.available {
            self.offset = 0;
            self.available = self.receiver.read_into(&mut self.bytes);
            if self.available == 0 {
                // Retry in about 3 ms. A short underrun is not end-of-stream.
                self.available = self.bytes.len() / 2;
                self.bytes[..self.available].fill(0);
            }
            self.gain = self.volume.load(Ordering::Relaxed) as f32 / (100. * 32768.);
        }
        let offset = self.offset;
        self.offset += 2;
        Some(i16::from_le_bytes([self.bytes[offset], self.bytes[offset + 1]]) as f32 * self.gain)
    }
}

impl Source for Feed {
    fn current_span_len(&self) -> Option<usize> {
        None
    }
    fn channels(&self) -> ChannelCount {
        ChannelCount::new(2).unwrap()
    }
    fn sample_rate(&self) -> SampleRate {
        SampleRate::new(SAMPLE_RATE).unwrap()
    }
    fn total_duration(&self) -> Option<Duration> {
        None
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn underruns_are_silent_and_do_not_replay_old_frames() {
        let mut feed = Feed::new(Receiver::new(), Arc::new(AtomicU8::new(50)));
        feed.bytes.fill(0xff);
        assert_eq!(feed.channels().get(), 2);
        assert_eq!(feed.sample_rate().get(), 44100);
        assert!(feed.take(4096).all(|sample| sample == 0.));
    }

    #[test]
    fn preserves_the_stereo_sign_and_local_gain() {
        let mut feed = Feed::new(Receiver::new(), Arc::new(AtomicU8::new(50)));
        feed.gain = 0.5 / 32768.;
        feed.bytes[..4].copy_from_slice(&[0, 128, 0, 64]);
        feed.available = 4;
        assert_eq!(feed.next(), Some(-0.5));
        assert_eq!(feed.next(), Some(0.25));
        assert_eq!(feed.next(), Some(0.));
    }
}
