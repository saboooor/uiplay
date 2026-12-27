use super::{Player, primary, theme};
use crate::settings::{Background, Settings, Tint};
use gpui::{App, Context, Div, Entity, Rgba, Window, div, prelude::*, px, rgb};
use luminescent_ui_gpui::{ColorPickerState, InputState, Theme, number_state};

#[derive(Clone, Copy, PartialEq)]
pub(super) enum Page {
    Receiver,
    Appearance,
}

/// The editable controls live only as long as Settings is open. Closing
/// without saving drops the preview and all edits on both tabs together.
pub(super) struct Editor {
    pub page: Page,
    pub artwork: bool,
    background: Background,
    strength: Entity<InputState>,
    color: Entity<ColorPickerState>,
}

impl Tint {
    pub(super) fn backdrop(self, artwork: Option<u32>) -> Option<Rgba> {
        if self.strength == 0 {
            return None;
        }
        let color = match self.background {
            Background::Artwork => artwork.unwrap_or(Tint::default().color),
            Background::Custom => self.color,
            Background::Off => return None,
        };
        // Keep even white artwork dark enough for the controls. The default
        // strength of 70 gives the original 42% opacity.
        Some(rgb(color).opacity(self.strength as f32 * 0.006))
    }
}

impl Editor {
    pub fn new(prefs: &Settings, window: &mut Window, cx: &mut App) -> Self {
        Self {
            page: Page::Receiver,
            artwork: prefs.artwork,
            background: prefs.tint.background,
            strength: cx.new(|cx| {
                number_state(window, cx)
                    .min(0.)
                    .max(100.)
                    .default_value(prefs.tint.strength.to_string())
            }),
            color: cx.new(|cx| {
                let mut state = ColorPickerState::new(window, cx);
                state.set_value(rgb(prefs.tint.color), window, cx);
                state
            }),
        }
    }

    pub fn tint(&self, saved: Tint, cx: &App) -> Result<Tint, &'static str> {
        let mut tint = Tint {
            background: self.background,
            ..saved
        };
        if self.background != Background::Off {
            tint.strength = self
                .strength
                .read(cx)
                .value()
                .parse::<u8>()
                .ok()
                .filter(|v| *v <= 100)
                .ok_or("Enter a whole number from 0 to 100 for tint strength.")?;
        }
        if self.background == Background::Custom {
            let value = self.color.read(cx).hex_input().read(cx).value();
            let hex = value.trim_start_matches('#');
            if !matches!(hex.len(), 3 | 6) {
                return Err("Use a color like #A855F7 or #ABC. Adjust opacity with Strength.");
            }
            let color = Rgba::try_from(value.as_ref()).map_err(|_| "Enter a valid hex color.")?;
            let byte = |v: f32| (v * 255.).round() as u8;
            tint.color = u32::from_be_bytes([0, byte(color.r), byte(color.g), byte(color.b)]);
        }
        Ok(tint)
    }

    fn appearance(&self, cx: &mut Context<Player>) -> Div {
        let ui = theme();
        let background = Theme {
            accent: rgb(0x7e22ce),
            ..ui
        }
        .select_menu("background", "Background", self.background)
        .options([
            (Background::Artwork, "Album artwork"),
            (Background::Custom, "Custom color"),
            (Background::Off, "Off"),
        ])
        .on_change(cx.listener(|player, choice, _, cx| {
            if let Some(editor) = &mut player.editor {
                editor.background = *choice;
                player.notice = None;
                cx.notify();
            }
        }));
        div()
            .flex()
            .flex_col()
            .gap_3()
            .child(
                div()
                    .flex()
                    .gap_3()
                    .child(ui.label("Background").min_w_0().flex_1().child(background))
                    .when(self.background != Background::Off, |row| {
                        row.child(
                            ui.label("Strength (%)")
                                .w_40()
                                .child(ui.number_input("Tint strength", &self.strength)),
                        )
                    }),
            )
            .when(self.background == Background::Custom, |d| {
                d.child(ui.color_picker(&self.color).horizontal(true))
            })
            .when(self.background == Background::Artwork, |d| {
                d.child(
                    div()
                        .text_sm()
                        .text_color(ui.secondary)
                        .child("Uses UiPlay purple when artwork is hidden or unavailable."),
                )
            })
    }
}

impl Player {
    pub(super) fn settings_panel(&self, editor: &Editor, cx: &mut Context<Self>) -> Div {
        let ui = theme();
        let owner = cx.entity().downgrade();
        let tabs = [
            (Page::Receiver, "Receiver"),
            (Page::Appearance, "Appearance"),
        ];
        ui.card()
            .w_full()
            .max_w(px(386.))
            .p_4()
            .child(
                ui.tabs("settings-tabs")
                    .children(tabs.into_iter().map(|(page, title)| {
                        ui.tab(title, editor.page == page)
                            .flex_1()
                            .when(editor.page == page, |tab| tab.text_color(rgb(0x200c32)))
                            .child(title)
                            .accessibility_label(title)
                            .on_click(cx.listener(move |this, _, _, cx| {
                                if let Some(editor) = &mut this.editor {
                                    editor.page = page;
                                    this.notice = None;
                                    cx.notify();
                                }
                            }))
                    })),
            )
            .when(editor.page == Page::Receiver, |panel| {
                panel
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
                        ui.toggle("artwork", editor.artwork, true)
                            .accessibility_label("Show album artwork")
                            .child("Show album artwork")
                            .on_change(move |enabled, _, _, cx| {
                                _ = owner.update(cx, |this, cx| {
                                    if let Some(editor) = &mut this.editor {
                                        editor.artwork = enabled;
                                        cx.notify();
                                    }
                                });
                            }),
                    )
            })
            .when(editor.page == Page::Appearance, |panel| {
                panel.child(editor.appearance(cx))
            })
            .child(
                div()
                    .flex()
                    .justify_end()
                    .gap_2()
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
}

#[cfg(test)]
mod tests {
    use super::*;
    use gpui::{Empty, TestAppContext};

    #[test]
    fn background_respects_artwork_choice_and_original_fallback() {
        let mut tint = Tint::default();
        let fallback = tint.backdrop(None).unwrap();
        assert_eq!(fallback.alpha(1.), rgb(0x45285e));
        assert!((fallback.a - 0.42).abs() < 0.001);
        assert_eq!(
            tint.backdrop(Some(0x13579b)).unwrap().alpha(1.),
            rgb(0x13579b)
        );
        tint.background = Background::Custom;
        assert_eq!(tint.backdrop(Some(0x13579b)), Some(fallback));
        tint.background = Background::Off;
        assert_eq!(tint.backdrop(Some(0x13579b)), None);
        tint.strength = 0;
        tint.background = Background::Artwork;
        assert_eq!(tint.backdrop(Some(0x13579b)), None);
    }

    #[gpui::test]
    fn editor_validates_only_visible_fields_and_preserves_leading_zeroes(cx: &mut TestAppContext) {
        cx.update(|cx| theme().init(cx));
        let (_, cx) = cx.add_window_view(|_, _| Empty);
        cx.update(|window, cx| {
            let prefs = Settings::default();
            let mut editor = Editor::new(&prefs, window, cx);
            assert_eq!(editor.tint(prefs.tint, cx).unwrap(), prefs.tint);
            editor.background = Background::Custom;
            let input = editor.color.read(cx).hex_input().clone();
            for invalid in ["#1", "#1234", "#12345678"] {
                input.update(cx, |field, cx| field.set_value(invalid, window, cx));
                assert!(editor.tint(prefs.tint, cx).is_err());
            }
            for hex in ["#08F", "#0088ff"] {
                input.update(cx, |field, cx| field.set_value(hex, window, cx));
                assert_eq!(editor.tint(prefs.tint, cx).unwrap().color, 0x0088ff);
            }
            editor
                .strength
                .update(cx, |field, cx| field.set_value("", window, cx));
            assert!(editor.tint(prefs.tint, cx).is_err());
            editor.background = Background::Off;
            let saved = editor.tint(prefs.tint, cx).unwrap();
            assert_eq!(saved.background, Background::Off);
            assert_eq!(saved.strength, prefs.tint.strength);
        });
    }
}
