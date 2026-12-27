use super::*;
use shairplay::{AudioCodec, AudioFormat, AudioHandler, TrackMetadata};
use std::{
    io::{BufRead, BufReader, Write},
    net::{Ipv4Addr, TcpListener, TcpStream, UdpSocket},
    process::Command,
    thread,
    time::{Duration, Instant},
};

fn format(channels: u8) -> AudioFormat {
    AudioFormat {
        codec: AudioCodec::Pcm,
        channels,
        bits: 32,
        sample_rate: SAMPLE_RATE,
    }
}

#[test]
fn validate_names_before_listening() {
    let receiver = Receiver::new();
    for name in ["  ", "room\nspeaker", &"🎧".repeat(13)] {
        assert!(matches!(
            receiver.start(name.to_owned(), String::new()),
            Err(ReceiverError::InvalidName)
        ));
    }
    assert_eq!(receiver.snapshot(), Snapshot::default());
    assert!(matches!(
        receiver.control(Transport::Next),
        Err(ReceiverError::NoRemote)
    ));
    assert!(receiver.read_pcm(u32::MAX).is_empty());
    receiver.stop();
}

#[test]
fn stereo_samples_are_bounded_and_reads_are_frame_aligned() {
    let stream = Stream::new("Desk".into());
    let mut audio = stream.audio_init(format(2));
    audio.audio_process(&[-1.1, 1.1, -0.5, 0.5]);
    let mut bytes = [42; 7];
    assert_eq!(stream.read_into(&mut bytes), 4);
    assert_eq!(bytes, [0, 128, 255, 127, 42, 42, 42]);
    assert_eq!(stream.read_into(&mut bytes[..3]), 0);
    assert_eq!(stream.read_into(&mut bytes), 4);
    assert_eq!(&bytes[..4], &[0, 192, 0, 64]);
    assert_eq!(stream.read_into(&mut bytes), 0);
    audio.audio_process(&vec![0.0; SAMPLE_RATE as usize * 2]);
    audio.audio_process(&[0.25, -0.25]);
    let mut read = vec![0; 2 * MAX_READ_FRAMES * FRAME_BYTES];
    let mut count = 0;
    loop {
        let n = stream.read_into(&mut read);
        if n == 0 {
            break;
        }
        assert!(n <= MAX_READ_FRAMES * FRAME_BYTES);
        count += n;
        if count == SAMPLE_RATE as usize {
            assert_eq!(&read[n - 4..n], &[0, 32, 0, 224]);
        }
    }
    assert_eq!(count, SAMPLE_RATE as usize);
}

#[test]
fn volume_mono_flush_and_late_packets() {
    let stream = Stream::new("Desk".into());
    let mut first = stream.audio_init(format(1));
    let mut bytes = [0; 8];
    stream.on_volume(-144.0);
    first.audio_process(&[1.0]);
    stream.on_volume(0.0);
    first.audio_process(&[-0.5]);
    assert_eq!(stream.read_into(&mut bytes), 8);
    assert_eq!(bytes, [0, 0, 0, 0, 0, 192, 0, 192]);
    first.audio_process(&[1.0]);
    first.audio_flush();
    assert_eq!(stream.snapshot().playback, Playback::Paused);
    assert_eq!(stream.read_into(&mut bytes), 0);

    let mut second = stream.audio_init(format(2));
    second.audio_process(&[0.5, 0.5]);
    first.audio_process(&[1.0]);
    first.audio_flush();
    assert_eq!(stream.read_into(&mut bytes), 4);
    stream.on_client_disconnected("127.0.0.1");
    second.audio_process(&[0.5, 0.5]);
    assert_eq!(stream.read_into(&mut bytes), 0);
    assert_eq!(stream.snapshot().playback, Playback::Listening);
    stream.audio_init(format(3)).audio_process(&[1.0; 3]);
    assert!(stream.snapshot().error.is_some());
    assert_eq!(stream.read_into(&mut bytes), 0);
}

#[test]
fn wrapped_progress_and_artwork_lifetime() {
    let stream = Stream::new("Desk".into());
    stream.on_metadata(&TrackMetadata {
        title: Some(" Test\0 ".into()),
        ..Default::default()
    });
    stream.on_progress(u32::MAX - 44_099, 0, 44_100);
    let view = stream.snapshot();
    assert_eq!(view.title, "Test");
    assert_eq!((view.position_ms, view.duration_ms), (1000, 2000));
    stream.on_progress(100, 90, 44_200);
    assert_eq!(stream.snapshot().position_ms, 0);
    let png = include_bytes!("../../qt/packaging/ca.saboor.uiplay.png");
    stream.on_coverart(png);
    let rev = stream.snapshot().artwork_revision;
    assert_ne!(rev, 0);
    assert_eq!(stream.artwork(rev), png);
    stream.on_metadata(&TrackMetadata {
        title: Some("Next".into()),
        ..Default::default()
    });
    assert!(stream.artwork(rev).is_empty());
    assert_eq!(stream.snapshot().duration_ms, 0);
    let mut oversized = png.to_vec();
    oversized[16..20].copy_from_slice(&10_000u32.to_be_bytes());
    stream.on_coverart(&oversized);
    assert_eq!(stream.snapshot().artwork_revision, 0);
    stream.on_coverart(b"invalid");
    assert_eq!(stream.snapshot().artwork_revision, 0);
}

struct Sender(BufReader<TcpStream>, usize);

impl Sender {
    fn request(&mut self, method: &str, headers: &str, data: &[u8]) -> String {
        self.1 += 1;
        let socket = self.0.get_mut();
        write!(socket, "{method} rtsp://127.0.0.1/1 RTSP/1.0\r\nCSeq: {}\r\n{headers}Content-Length: {}\r\n\r\n", self.1, data.len()).unwrap();
        socket.write_all(data).unwrap();
        let mut reply = String::new();
        while !reply.ends_with("\r\n\r\n") {
            assert!(
                self.0.read_line(&mut reply).unwrap() > 0,
                "{method}: {reply}"
            );
        }
        assert!(reply.starts_with("RTSP/1.0 200"), "{method}: {reply}");
        reply
    }
}

fn until(mut condition: impl FnMut() -> bool) {
    let deadline = Instant::now() + Duration::from_secs(3);
    while !condition() {
        assert!(Instant::now() < deadline, "timed out waiting for receiver");
        thread::sleep(Duration::from_millis(5));
    }
}

#[test]
fn loopback() {
    // shairplay skips multicast registration in CI. Set it in a child process
    // so running cargo test locally never advertises a test service on the LAN.
    if std::env::var_os("CI").is_none() {
        let result = Command::new(std::env::current_exe().unwrap())
            .args(["--exact", "tests::loopback", "--nocapture"])
            .env("CI", "1")
            .status()
            .unwrap();
        assert!(result.success());
        return;
    }
    let local = Ipv4Addr::LOCALHOST;
    let bind = |port| {
        BindConfig::new()
            .addrs([local.into()])
            .port(port)
            .exact_port()
    };
    let receiver = Receiver::new();
    let blocker = TcpListener::bind((local, 0)).unwrap();
    assert!(
        receiver
            .start_on("Desk", "", bind(blocker.local_addr().unwrap().port()))
            .is_err()
    );
    assert_eq!(receiver.snapshot().playback, Playback::Stopped);
    let port = receiver.start_on(" Desk ", "", bind(0)).unwrap();
    assert_eq!(receiver.snapshot().name, "Desk");
    assert_eq!(receiver.snapshot().port, port);
    assert!(matches!(
        receiver.start_on("New", "", bind(0)),
        Err(ReceiverError::AlreadyRunning)
    ));
    let saved_id = receiver.snapshot().device_id;
    assert_eq!(saved_id.len(), 12);
    let socket = TcpStream::connect((local, port)).unwrap();
    socket
        .set_read_timeout(Some(Duration::from_secs(3)))
        .unwrap();
    let mut sender = Sender(BufReader::new(socket), 0);
    sender.request("OPTIONS", "", &[]);
    sender.request("ANNOUNCE", "Content-Type: application/sdp\r\n",
        b"v=0\r\no=UiPlay 1 0 IN IP4 127.0.0.1\r\ns=Test\r\nc=IN IP4 127.0.0.1\r\nt=0 0\r\nm=audio 0 RTP/AVP 96\r\na=rtpmap:96 L16/44100/2\r\n");
    let reply = sender.request(
        "SETUP",
        "Transport: RTP/AVP/UDP;unicast;mode=record;control_port=0;timing_port=0\r\n",
        &[],
    );
    let port_str = reply.split_once("server_port=").expect("RTP port").1;
    let data_port: u16 = port_str.split([';', '\r']).next().unwrap().parse().unwrap();
    sender.request("RECORD", "", &[]);
    sender.request(
        "SET_PARAMETER",
        "Content-Type: application/x-dmap-tagged\r\n",
        b"mlit\0\0\0\x0cminm\0\0\0\x04Test",
    );
    sender.request(
        "SET_PARAMETER",
        "Content-Type: text/parameters\r\n",
        b"progress: 100/44200/88300\r\n",
    );
    let audio = UdpSocket::bind((local, 0)).unwrap();
    let packet = [0x80, 96, 0, 1, 0, 0, 0, 1, 0, 0, 0, 2, 0x40, 0, 0xc0, 0];
    audio.send_to(&packet, (local, data_port)).unwrap();
    until(|| receiver.snapshot().playback == Playback::Playing);
    let view = receiver.snapshot();
    assert_eq!(view.title, "Test");
    assert_eq!((view.position_ms, view.duration_ms), (1000, 2000));
    assert_eq!(receiver.read_pcm(8), [0, 64, 0, 192]);
    sender.request("TEARDOWN", "", &[]);
    until(|| receiver.snapshot().playback == Playback::Listening);
    assert_eq!(receiver.snapshot().title, "");
    receiver.stop();
    receiver.stop();
    assert_eq!(receiver.snapshot(), Snapshot::default());
    assert_eq!(
        receiver.start_on("Again", &saved_id, bind(port)).unwrap(),
        port
    );
    assert_eq!(receiver.snapshot().device_id, saved_id);
    receiver.stop();
}
