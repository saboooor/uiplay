#![cfg_attr(target_os = "windows", windows_subsystem = "windows")]

mod engine;
mod output;
mod player;
mod settings;

use gpui::{App, Bounds, QuitMode, WindowBounds, WindowOptions, prelude::*, px, size};
use gpui_platform::application;
use luminescent_ui_gpui::Root;
use player::Player;
use settings::{Settings, settings_path};

fn main() -> anyhow::Result<()> {
    let path = settings_path();
    let (prefs, notice) = match path.as_deref().map(Settings::load).transpose() {
        Ok(settings) => (settings.unwrap_or_default(), None),
        Err(_) => (
            Settings::default(),
            Some("Could not read preferences. Using defaults.".to_string()),
        ),
    };
    let (engine, updates) = engine::Engine::launch(prefs.clone(), path)?;
    application()
        .with_quit_mode(QuitMode::LastWindowClosed)
        .run(move |cx: &mut App| {
            player::theme().init(cx);
            let bounds = Bounds::centered(None, size(px(900.), px(590.)), cx);
            cx.open_window(
                WindowOptions {
                    window_bounds: Some(WindowBounds::Windowed(bounds)),
                    window_min_size: Some(size(px(420.), px(520.))),
                    app_id: Some("ca.saboor.uiplay.gpui".into()),
                    ..Default::default()
                },
                move |window, cx| {
                    window.set_window_title("UiPlay");
                    let player =
                        cx.new(|cx| Player::new(window, cx, prefs, engine, updates, notice));
                    cx.new(|cx| Root::new(player, window, cx))
                },
            )
            .detach_and_log_err(cx);
            cx.activate(true);
        });
    Ok(())
}
