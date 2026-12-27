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
use std::{cell::Cell, rc::Rc};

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
    let startup_error = Rc::new(Cell::new(None));
    let failure = startup_error.clone();
    application()
        .with_quit_mode(QuitMode::LastWindowClosed)
        .run(move |cx: &mut App| {
            player::theme().init(cx);
            let bounds = Bounds::centered(None, size(px(900.), px(590.)), cx);
            let opening = if cfg!(target_os = "linux") && cx.graphical_environment().is_none() {
                // GPUI can open an invisible window on Linux without a display server.
                gpui::Task::ready(Err(anyhow::anyhow!("No graphical display is available")))
            } else {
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
            };
            cx.spawn(async move |cx| match opening.await {
                Ok(_) => cx.update(|cx| cx.activate(true)),
                Err(error) => {
                    // LastWindowClosed cannot fire if the first window never opened.
                    failure.set(Some(error));
                    cx.update(|cx| cx.quit());
                }
            })
            .detach();
        });
    if let Some(error) = startup_error.take() {
        let error = error.context("Could not open the UiPlay window");
        #[cfg(windows)]
        show_startup_error(&error);
        return Err(error);
    }
    Ok(())
}

// The Windows GUI executable has no console to display the startup error.
#[cfg(windows)]
fn show_startup_error(error: &anyhow::Error) {
    use windows_sys::Win32::UI::WindowsAndMessaging::{MB_ICONERROR, MessageBoxW};
    use windows_sys::core::w;

    let text: Vec<_> = format!("{error:#}\0").encode_utf16().collect();
    // SAFETY: Both strings are null-terminated and live until the dialog returns.
    unsafe {
        MessageBoxW(
            std::ptr::null_mut(),
            text.as_ptr(),
            w!("UiPlay startup error"),
            MB_ICONERROR,
        );
    }
}
