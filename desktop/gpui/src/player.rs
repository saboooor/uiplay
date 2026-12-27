use crate::{
    engine::{Engine, Request, State},
    settings::{Settings, valid_name},
};
use gpui::{
    Context, Div, Entity, FontWeight, Image, ImageFormat, ObjectFit, Role, Window, div, img,
    linear_color_stop, linear_gradient, prelude::*, px, relative, rgb, rgba, svg,
};
use luminescent_ui_gpui::{
    Button, InputEvent, InputState, RangeEvent, RangeState, Theme, range_state,
};
use std::sync::{Arc, atomic::Ordering};
use uiplay_core::{Playback, Transport};

macro_rules! icon {
    ($name:literal, $size:expr) => {
        svg()
            .data(include_bytes!(concat!("../icons/", $name, ".svg")))
            .text_color(theme().text)
            .size(px($size))
    };
}

pub fn theme() -> Theme {
    // The Tauri frontend overrides Luminescent's grays with the neutral scale.
    Theme {
        text: rgb(0xfafafa),
        secondary: rgb(0xa3a3a3),
        card: rgba(0x19191ddb),
        input: rgb(0x29292e),
        hover: rgb(0x3b3b43),
        accent: rgb(0xc084fc),
        border: rgba(0xdfdfdfaa),
        gradient: rgb(0x0a0a0a),
        radius: 20.,
    }
}

fn clock(ms: u64) -> String {
    let time = ms / 1000;
    if time < 3600 {
        format!("{}:{:02}", time / 60, time % 60)
    } else {
        format!("{}:{:02}:{:02}", time / 3600, time / 60 % 60, time % 60)
    }
}

fn primary(id: &'static str, title: &'static str) -> Button {
    let ui = theme();
    ui.button(id)
        .rounded_full()
        .px_6()
        .py_3()
        .bg(ui.accent)
        .border_color(ui.edge(ui.accent))
        .text_color(rgb(0x200c32))
        .font_weight(FontWeight::SEMIBOLD)
        .hover(|s| s.bg(rgb(0xd8b4fe)))
        .active(|s| s.bg(rgb(0xa855f7)))
        .focus_visible(|s| s.border_color(ui.text))
        .accessibility_label(title)
        .child(title)
}

pub struct Player {
    engine: Engine,
    state: State,
    sent: u64,
    controlling: bool,
    prefs: Settings,
    name: Entity<InputState>,
    level: Entity<RangeState>,
    logo: Arc<Image>,
    settings: bool,
    artwork: bool,
    notice: Option<String>,
}

impl Player {
    pub fn new(
        window: &mut Window,
        cx: &mut Context<Self>,
        prefs: Settings,
        engine: Engine,
        updates: async_channel::Receiver<State>,
        notice: Option<String>,
    ) -> Self {
        let name = cx.new(|cx| InputState::new(window, cx).default_value(prefs.name.clone()));
        cx.subscribe(&name, |this, _, event, cx| {
            if this.settings && matches!(event, InputEvent::PressEnter { .. }) {
                this.save(cx);
            }
        })
        .detach();
        let level = cx.new(|_| range_state(0., 100., 1., prefs.volume as f32));
        cx.subscribe(&level, |this, _, event, cx| {
            let value = match event {
                RangeEvent::Change(value) | RangeEvent::Release(value) => value.end() as u8,
            };
            this.engine.volume.store(value, Ordering::Relaxed);
            if matches!(event, RangeEvent::Release(_)) && this.prefs.volume != value {
                this.prefs.volume = value;
                this.send(Request::Save(this.prefs.clone()), cx);
            }
            cx.notify();
        })
        .detach();
        cx.spawn(async move |this, cx| {
            while let Ok(state) = updates.recv().await {
                if this
                    .update(cx, |this, cx| {
                        if state.artwork != this.state.artwork
                            && let Some(old) = this.state.artwork.take()
                        {
                            cx.drop_image(old, None);
                        }
                        this.state = state;
                        cx.notify();
                    })
                    .is_err()
                {
                    break;
                }
            }
        })
        .detach();
        Self {
            engine,
            state: State::default(),
            sent: 0,
            controlling: false,
            name,
            level,
            artwork: prefs.artwork,
            prefs,
            settings: false,
            notice,
            logo: Arc::new(Image::from_bytes(
                ImageFormat::Png,
                include_bytes!("../../../qt/packaging/ca.saboor.uiplay.png").to_vec(),
            )),
        }
    }

    fn send(&mut self, request: Request, cx: &mut Context<Self>) {
        if self.engine.send(request).is_ok() {
            self.sent += 1;
            self.notice = None;
        } else {
            self.notice = Some("The receiver stopped unexpectedly. Reopen UiPlay to retry.".into());
        }
        cx.notify();
    }

    fn busy(&self) -> bool {
        self.state.completed < self.sent
    }

    fn control(&mut self, action: Transport, cx: &mut Context<Self>) {
        // DACP discovery can take seconds. Keep stop, volume and audio updates
        // independent of a slow sender, and ignore errors from a previous track.
        if self.controlling || !self.state.snapshot.can_control {
            return;
        }
        self.controlling = true;
        self.notice = None;
        let revision = self.state.snapshot.audio_revision;
        let receiver = self.engine.receiver.clone();
        let task = cx.background_spawn(async move { receiver.control(action) });
        cx.spawn(async move |this, cx| {
            let result = task.await;
            _ = this.update(cx, |this, cx| {
                this.controlling = false;
                if let Err(error) = result
                    && this.state.snapshot.audio_revision == revision
                    && !this.settings
                {
                    this.notice = Some(error.to_string());
                }
                cx.notify();
            });
        })
        .detach();
        cx.notify();
    }

    fn edit(&mut self, open: bool, window: &mut Window, cx: &mut Context<Self>) {
        self.settings = open;
        self.notice = None;
        if open {
            self.artwork = self.prefs.artwork;
            self.name.update(cx, |name, cx| {
                name.set_value(self.prefs.name.clone(), window, cx);
                name.focus(window, cx);
            });
        }
        cx.notify();
    }

    fn save(&mut self, cx: &mut Context<Self>) {
        let name = self.name.read(cx).value();
        if !valid_name(&name) {
            self.notice =
                Some("Use a receiver name of 1–50 UTF-8 bytes without control characters.".into());
            cx.notify();
            return;
        }
        self.prefs.name = name.trim().to_owned();
        self.prefs.artwork = self.artwork;
        self.settings = false;
        self.send(Request::Save(self.prefs.clone()), cx);
    }

    fn header(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let ui = theme();
        let active = self.state.snapshot.playback != Playback::Stopped;
        let home = ui
            .button_item("home")
            .flex_none()
            .rounded_full()
            .border_0()
            .text_sm()
            .font_weight(FontWeight::SEMIBOLD)
            .accessibility_label("UiPlay home")
            .child(icon!("Airplay", 19.))
            .child("UiPlay")
            .on_click(cx.listener(|this, _, window, cx| this.edit(false, window, cx)));
        let actions = div()
            .flex()
            .items_center()
            .gap_2()
            .when(active, |d| {
                d.child(
                    ui.button("stop")
                        .rounded_full()
                        .text_sm()
                        .disabled(self.busy())
                        .child(icon!("Square", 13.))
                        .child("Stop")
                        .accessibility_label("Stop receiver")
                        .on_click(cx.listener(|this, _, _, cx| this.send(Request::Stop, cx))),
                )
            })
            .child(
                ui.button_item("settings")
                    .flex_none()
                    .rounded_full()
                    .size_10()
                    .accessibility_label(if self.settings {
                        "Back to player"
                    } else {
                        "Settings"
                    })
                    .when(self.settings, |d| d.child(icon!("ArrowLeft", 20.)))
                    .when(!self.settings, |d| d.child(icon!("Settings", 20.)))
                    .on_click(
                        cx.listener(|this, _, window, cx| this.edit(!this.settings, window, cx)),
                    ),
            );
        Theme {
            card: rgba(0x19191c99),
            ..ui
        }
        .nav("header")
        .start(home)
        .end(actions)
    }

    fn settings(&self, cx: &mut Context<Self>) -> Div {
        let ui = theme();
        let owner = cx.entity().downgrade();
        ui.card()
            .w_full()
            .max_w(px(430.))
            .gap_4()
            .child(
                div()
                    .text_2xl()
                    .font_weight(FontWeight::BOLD)
                    .child("Settings"),
            )
            .child(
                ui.label("Receiver name")
                    .child(ui.input("Receiver name", &self.name)),
            )
            .child(
                div()
                    .text_sm()
                    .text_color(ui.secondary)
                    .child("Name changes apply the next time you start the receiver."),
            )
            .child(
                ui.toggle("artwork", self.artwork, true)
                    .accessibility_label("Show album artwork")
                    .child("Show album artwork")
                    .on_change(move |enabled, _, _, cx| {
                        _ = owner.update(cx, |this, cx| {
                            this.artwork = enabled;
                            cx.notify();
                        });
                    }),
            )
            .child(
                div()
                    .flex()
                    .justify_end()
                    .gap_2()
                    .mt_2()
                    .child(
                        ui.button("cancel").rounded_full().child("Cancel").on_click(
                            cx.listener(|this, _, window, cx| this.edit(false, window, cx)),
                        ),
                    )
                    .child(
                        primary("save", "Save")
                            .on_click(cx.listener(|this, _, _, cx| this.save(cx))),
                    ),
            )
    }

    fn idle(&self, cx: &mut Context<Self>) -> Div {
        let ui = theme();
        let snap = &self.state.snapshot;
        let stopped = snap.playback == Playback::Stopped;
        let name = if stopped {
            &self.prefs.name
        } else {
            &snap.name
        };
        div()
            .flex()
            .flex_col()
            .items_center()
            .gap_3()
            .text_center()
            .w_full()
            .max_w(px(520.))
            .child(img(self.logo.clone()).size(px(108.)))
            .child(
                div()
                    .text_size(px(42.))
                    .line_height(px(52.))
                    .font_weight(FontWeight::BOLD)
                    .text_color(rgb(0xedd5ff))
                    .child(if stopped {
                        "UiPlay"
                    } else {
                        "Ready for AirPlay"
                    }),
            )
            .child(div().text_lg().text_color(ui.secondary).child(if stopped {
                format!("Receive audio on this computer as {name}.")
            } else {
                format!("Select {name} in AirPlay on a device on the same network.")
            }))
            .when(stopped, |d| {
                d.child(
                    div().mt_3().child(
                        primary(
                            "start",
                            if self.busy() {
                                "Starting…"
                            } else {
                                "Start receiver"
                            },
                        )
                        .disabled(self.busy())
                        .on_click(cx.listener(|this, _, _, cx| this.send(Request::Start, cx))),
                    ),
                )
                .child(
                    div()
                        .text_sm()
                        .text_color(ui.secondary)
                        .child("Anyone on the local network can send audio."),
                )
            })
            .when(!stopped, |d| {
                d.child(
                    div()
                        .flex()
                        .gap_2()
                        .items_center()
                        .mt_3()
                        .text_sm()
                        .text_color(rgb(0xa7f3d0))
                        .child(div().size_2().bg(rgb(0x6ee7b7)).rounded_full())
                        .child(format!("Listening on port {}", snap.port)),
                )
            })
    }

    fn transport(&self, cx: &mut Context<Self>) -> Div {
        let ui = theme();
        let playing = self.state.snapshot.playback == Playback::Playing;
        let button =
            |id: &'static str, title: &'static str, action: Transport, cx: &mut Context<Self>| {
                ui.button_item(id)
                    .flex_none()
                    .rounded_full()
                    .size_12()
                    .accessibility_label(title)
                    .disabled(self.busy() || self.controlling || !self.state.snapshot.can_control)
                    .on_click(cx.listener(move |this, _, _, cx| this.control(action, cx)))
            };
        div()
            .flex()
            .items_center()
            .justify_center()
            .gap_3()
            .child(
                button("previous", "Previous track", Transport::Previous, cx)
                    .child(icon!("SkipBack", 21.)),
            )
            .child(
                button(
                    "toggle",
                    if playing { "Pause" } else { "Play" },
                    Transport::Toggle,
                    cx,
                )
                .size(px(56.))
                .bg(rgba(0xffffff22))
                .when(playing, |b| b.child(icon!("Pause", 23.)))
                .when(!playing, |b| b.child(icon!("Play", 23.))),
            )
            .child(
                button("next", "Next track", Transport::Next, cx).child(icon!("SkipForward", 21.)),
            )
    }

    fn playing(&self, compact: bool, cx: &mut Context<Self>) -> Div {
        let ui = theme();
        let snap = &self.state.snapshot;
        let title = if !snap.title.is_empty() {
            snap.title.clone()
        } else {
            match snap.playback {
                Playback::Connected => "Connecting…",
                Playback::Paused => "Audio paused",
                _ => "AirPlay audio",
            }
            .into()
        };
        let art = div()
            .flex_none()
            .flex()
            .items_center()
            .justify_center()
            .size(px(if compact { 138. } else { 276. }))
            .rounded(px(22.))
            .bg(rgba(0xffffff0c))
            .overflow_hidden()
            .when_some(self.state.artwork.clone(), |d, art| {
                d.child(
                    img(art)
                        .size_full()
                        .object_fit(ObjectFit::Cover)
                        .rounded(px(22.)),
                )
            })
            .when(self.state.artwork.is_none(), |d| {
                d.child(icon!("Disc3", 76.).text_color(ui.accent))
            });
        let level = self.level.read(cx).value().end() as u8;
        let details = div()
            .flex()
            .flex_col()
            .min_w_0()
            .gap_2()
            .when(compact, |d| d.w_full().text_center())
            .when(!compact, |d| d.flex_1())
            .child(
                div()
                    .truncate()
                    .text_2xl()
                    .font_weight(FontWeight::BOLD)
                    .child(title),
            )
            .when(!snap.artist.is_empty(), |d| {
                d.child(
                    div()
                        .truncate()
                        .text_xl()
                        .text_color(rgb(0xd4d4d4))
                        .child(snap.artist.clone()),
                )
            })
            .when(!snap.album.is_empty(), |d| {
                d.child(
                    div()
                        .truncate()
                        .text_color(ui.secondary)
                        .child(snap.album.clone()),
                )
            })
            .when(snap.duration_ms != 0, |d| {
                d.child(
                    div()
                        .w_full()
                        .mt_3()
                        .h(px(6.))
                        .rounded_full()
                        .bg(rgba(0xffffff19))
                        .child(div().h_full().rounded_full().bg(ui.accent).w(relative(
                            (snap.position_ms as f32 / snap.duration_ms as f32).clamp(0., 1.),
                        ))),
                )
                .child(
                    div()
                        .flex()
                        .justify_between()
                        .text_sm()
                        .text_color(ui.secondary)
                        .child(clock(snap.position_ms))
                        .child(clock(snap.duration_ms)),
                )
            })
            .child(self.transport(cx))
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap_3()
                    .text_color(ui.secondary)
                    .when(level == 0, |d| d.child(icon!("VolumeX", 19.)))
                    .when(level != 0, |d| d.child(icon!("Volume2", 19.)))
                    .child(
                        div()
                            .flex_1()
                            .child(ui.range_input("Local volume", &self.level)),
                    )
                    .child(
                        div()
                            .w_12()
                            .text_right()
                            .text_sm()
                            .child(format!("{level}%")),
                    ),
            )
            .when(!snap.can_control, |d| {
                d.child(
                    div()
                        .text_sm()
                        .text_center()
                        .text_color(ui.secondary)
                        .child("Control playback on the sending device."),
                )
            });
        div()
            .flex()
            .w_full()
            .max_w(px(780.))
            .items_center()
            .justify_center()
            .when(compact, |d| d.flex_col().gap_4())
            .when(!compact, |d| d.flex_row().gap_10())
            .child(art)
            .child(details)
    }
}

impl Render for Player {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let snap = &self.state.snapshot;
        let message = self
            .notice
            .clone()
            .or_else(|| self.state.message.clone())
            .or_else(|| snap.error.clone());
        let compact = window.viewport_size().width < px(720.);
        let content = if self.settings {
            self.settings(cx)
        } else if matches!(snap.playback, Playback::Stopped | Playback::Listening) {
            self.idle(cx)
        } else {
            self.playing(compact, cx)
        };
        let backdrop = rgb(self.state.tint.unwrap_or(0x45285e)).opacity(0.42);
        div()
            .size_full()
            .bg(rgb(0x0a0a0a))
            .text_color(theme().text)
            .on_key_down(cx.listener(|this, event: &gpui::KeyDownEvent, window, cx| {
                if this.settings && event.keystroke.key == "escape" {
                    this.edit(false, window, cx);
                }
            }))
            .child(
                div()
                    .size_full()
                    .flex()
                    .flex_col()
                    .bg(linear_gradient(
                        153.,
                        linear_color_stop(backdrop, 0.),
                        linear_color_stop(rgba(0x10101744), 0.78),
                    ))
                    .child(self.header(cx))
                    .child(
                        div()
                            .id("main")
                            .flex_1()
                            .min_h_0()
                            .overflow_y_scroll()
                            .child(
                                div()
                                    .min_h_full()
                                    .flex()
                                    .flex_col()
                                    .items_center()
                                    .justify_center()
                                    .gap_4()
                                    .p_6()
                                    .child(content)
                                    .when_some(message, |d, text| {
                                        d.child(
                                            div()
                                                .id("error")
                                                .role(Role::Alert)
                                                .text_color(rgb(0xfda4af))
                                                .text_sm()
                                                .text_center()
                                                .max_w(px(500.))
                                                .child(text),
                                        )
                                    }),
                            ),
                    ),
            )
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use gpui::TestAppContext;

    #[gpui::test]
    fn keyboard_editing_validates_and_discards_changes(cx: &mut TestAppContext) {
        cx.update(|cx| theme().init(cx));
        let dir = tempfile::tempdir().unwrap();
        let prefs = Settings::default();
        let (engine, _events) =
            Engine::launch(prefs.clone(), Some(dir.path().join("prefs.json"))).unwrap();
        // GPUI tests must wake the foreground executor on the test thread.
        let (_sender, updates) = async_channel::bounded(1);
        let (view, cx) =
            cx.add_window_view(|window, cx| Player::new(window, cx, prefs, engine, updates, None));
        cx.update(|window, cx| {
            view.update(cx, |player, cx| player.edit(true, window, cx));
            window.draw(cx).clear(cx);
        });
        cx.simulate_keystrokes(if cfg!(target_os = "macos") {
            "cmd-a"
        } else {
            "ctrl-a"
        });
        cx.simulate_input("  ");
        cx.simulate_keystrokes("enter");
        view.read_with(cx, |v, _| {
            assert!(v.settings);
            assert!(v.notice.is_some());
        });
        cx.simulate_input("Desk");
        cx.simulate_keystrokes("escape");
        view.read_with(cx, |v, _| {
            assert!(!v.settings);
            assert_eq!(v.prefs.name, "UiPlay");
        });
        cx.update(|window, cx| {
            view.update(cx, |player, cx| player.edit(true, window, cx));
            window.draw(cx).clear(cx);
        });
        cx.simulate_keystrokes(if cfg!(target_os = "macos") {
            "cmd-a"
        } else {
            "ctrl-a"
        });
        cx.simulate_input(" Desk ");
        cx.simulate_keystrokes("enter");
        view.read_with(cx, |v, _| {
            assert!(!v.settings);
            assert_eq!(v.prefs.name, "Desk");
        });
    }

    #[test]
    fn clock_formats_tracks_and_long_recordings() {
        assert_eq!(clock(999), "0:00");
        assert_eq!(clock(65_000), "1:05");
        assert_eq!(clock(7_384_000), "2:03:04");
    }
}
