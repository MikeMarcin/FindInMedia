#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod backend;

use anyhow::Result;
use fim_core::{CollectionSummary, MediaSummary, SearchResult};
#[cfg(target_os = "macos")]
use slint::winit_030::{winit::window::WindowLevel, WinitWindowAccessor};
use slint::{CloseRequestResponse, ComponentHandle, ModelRc, SharedString, VecModel, Weak};
use std::rc::Rc;
#[cfg(target_os = "macos")]
use std::sync::OnceLock;
use std::sync::{
    atomic::{AtomicU64, Ordering},
    Arc, Mutex,
};
use std::thread;
use std::time::Duration;

slint::include_modules!();

#[cfg(target_os = "macos")]
const NATIVE_MENU_ABOUT_ID: &str = "findinmedia.about";
#[cfg(target_os = "macos")]
const NATIVE_MENU_SETTINGS_ID: &str = "findinmedia.settings";
#[cfg(target_os = "macos")]
static NATIVE_MENU_TARGETS: OnceLock<Mutex<Option<(Weak<AppWindow>, Weak<SettingsWindow>)>>> =
    OnceLock::new();

#[derive(Default)]
struct AppState {
    search_generation: AtomicU64,
    transcript_generation: AtomicU64,
    scope_collection_ids: Mutex<Vec<Option<i64>>>,
}

#[derive(Clone)]
struct SearchSnapshot {
    query: String,
    mode: String,
    profile: Option<String>,
    explain: bool,
    offline: bool,
    collection_id: Option<i64>,
}

#[derive(Clone)]
struct LibraryUpdate {
    media_rows: Vec<MediaRowData>,
    collection_rows: Vec<CollectionRowData>,
    scope_labels: Vec<SharedString>,
    scope_ids: Vec<Option<i64>>,
    media_count: String,
}

fn main() -> Result<()> {
    #[cfg(target_os = "macos")]
    prepare_native_menu_event_handler();
    #[cfg(target_os = "macos")]
    select_winit_backend_without_default_menu()?;

    let app = AppWindow::new()?;
    let settings = SettingsWindow::new()?;
    let state = Arc::new(AppState::default());

    apply_theme_override(&app);
    settings.set_theme_index(app.get_theme_index());
    sync_settings_from_app(&app, &settings);
    set_empty_models(&app);
    wire_callbacks(&app, &settings, state.clone());
    load_initial(app.as_weak(), settings.as_weak(), state);
    #[cfg(target_os = "macos")]
    set_native_menu_targets(app.as_weak(), settings.as_weak());
    #[cfg(target_os = "macos")]
    let _native_menu = install_native_app_menu()?;

    app.run()?;
    Ok(())
}

fn apply_theme_override(app: &AppWindow) {
    match std::env::var("FINDINMEDIA_THEME")
        .unwrap_or_default()
        .to_ascii_lowercase()
        .as_str()
    {
        "dark" => app.set_theme_index(1),
        "light" => app.set_theme_index(2),
        _ => {}
    }
}

#[cfg(target_os = "macos")]
struct NativeAppMenu {
    _menu: muda::Menu,
}

#[cfg(target_os = "macos")]
fn select_winit_backend_without_default_menu() -> Result<()> {
    let backend = i_slint_backend_winit::Backend::builder()
        .with_default_menu_bar(false)
        .build()?;
    slint::platform::set_platform(Box::new(backend))?;
    Ok(())
}

#[cfg(target_os = "macos")]
fn native_menu_targets() -> &'static Mutex<Option<(Weak<AppWindow>, Weak<SettingsWindow>)>> {
    NATIVE_MENU_TARGETS.get_or_init(|| Mutex::new(None))
}

#[cfg(target_os = "macos")]
fn prepare_native_menu_event_handler() {
    let _ = native_menu_targets();
    muda::MenuEvent::set_event_handler(Some(|event: muda::MenuEvent| {
        let section = match event.id().as_ref() {
            NATIVE_MENU_ABOUT_ID => Some(Some(0)),
            NATIVE_MENU_SETTINGS_ID => Some(None),
            _ => None,
        };
        let Some(section) = section else {
            return;
        };

        let _ = slint::invoke_from_event_loop(move || {
            let targets = native_menu_targets()
                .lock()
                .ok()
                .and_then(|guard| guard.clone());
            let Some((app_weak, settings_weak)) = targets else {
                return;
            };
            if let (Some(app), Some(settings)) = (app_weak.upgrade(), settings_weak.upgrade()) {
                show_settings_window(&app, &settings, section);
            }
        });
    }));
}

#[cfg(target_os = "macos")]
fn set_native_menu_targets(app: Weak<AppWindow>, settings: Weak<SettingsWindow>) {
    if let Ok(mut targets) = native_menu_targets().lock() {
        *targets = Some((app, settings));
    }
}

#[cfg(target_os = "macos")]
fn install_native_app_menu() -> Result<NativeAppMenu> {
    use muda::accelerator::{Accelerator, Code, CMD_OR_CTRL};
    use muda::{Menu, MenuItem, PredefinedMenuItem, Submenu};

    let menu = Menu::new();
    let app_menu = Submenu::new("Find in Media", true);
    let edit_menu = Submenu::new("Edit", true);

    let about = MenuItem::with_id(NATIVE_MENU_ABOUT_ID, "About Find in Media", true, None);
    let settings = MenuItem::with_id(
        NATIVE_MENU_SETTINGS_ID,
        "Settings...",
        true,
        Some(Accelerator::new(Some(CMD_OR_CTRL), Code::Comma)),
    );
    let app_separator_1 = PredefinedMenuItem::separator();
    let app_separator_2 = PredefinedMenuItem::separator();
    let app_separator_3 = PredefinedMenuItem::separator();
    let services = PredefinedMenuItem::services(None);
    let hide = PredefinedMenuItem::hide(None);
    let hide_others = PredefinedMenuItem::hide_others(None);
    let show_all = PredefinedMenuItem::show_all(None);
    let quit = PredefinedMenuItem::quit(None);

    app_menu.append_items(&[
        &about,
        &app_separator_1,
        &settings,
        &app_separator_2,
        &services,
        &app_separator_3,
        &hide,
        &hide_others,
        &show_all,
        &PredefinedMenuItem::separator(),
        &quit,
    ])?;

    let undo = PredefinedMenuItem::undo(None);
    let redo = PredefinedMenuItem::redo(None);
    let cut = PredefinedMenuItem::cut(None);
    let copy = PredefinedMenuItem::copy(None);
    let paste = PredefinedMenuItem::paste(None);
    let select_all = PredefinedMenuItem::select_all(None);
    let edit_separator_1 = PredefinedMenuItem::separator();
    let edit_separator_2 = PredefinedMenuItem::separator();
    edit_menu.append_items(&[
        &undo,
        &redo,
        &edit_separator_1,
        &cut,
        &copy,
        &paste,
        &edit_separator_2,
        &select_all,
    ])?;

    menu.append(&app_menu)?;
    menu.append(&edit_menu)?;
    menu.init_for_nsapp();

    Ok(NativeAppMenu { _menu: menu })
}

fn show_settings_window(app: &AppWindow, settings: &SettingsWindow, section: Option<i32>) {
    sync_settings_from_app(app, settings);
    if let Some(section) = section {
        settings.set_active_section(section);
    }
    if let Err(error) = settings.show() {
        app.set_error_message(format!("{error:#}").into());
    }
    #[cfg(target_os = "macos")]
    schedule_raise_settings_window(settings.as_weak());
}

#[cfg(target_os = "macos")]
fn schedule_raise_settings_window(settings_weak: Weak<SettingsWindow>) {
    focus_settings_window(&settings_weak);
    for delay_ms in [50, 150, 300, 600] {
        let weak = settings_weak.clone();
        slint::Timer::single_shot(Duration::from_millis(delay_ms), move || {
            focus_settings_window(&weak);
        });
    }
}

#[cfg(target_os = "macos")]
fn focus_settings_window(settings_weak: &Weak<SettingsWindow>) {
    let Some(settings) = settings_weak.upgrade() else {
        return;
    };
    let _ = settings.window().with_winit_window(|window| {
        window.set_visible(true);
        window.set_minimized(false);
        window.set_window_level(WindowLevel::AlwaysOnTop);
        window.focus_window();
    });
    settings.window().request_redraw();
}

#[cfg(target_os = "macos")]
fn normalize_settings_window(settings: &SettingsWindow) {
    let _ = settings.window().with_winit_window(|window| {
        window.set_window_level(WindowLevel::Normal);
    });
}

fn wire_callbacks(app: &AppWindow, settings: &SettingsWindow, state: Arc<AppState>) {
    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    app.on_open_settings(move || {
        if let (Some(app), Some(settings)) = (app_weak.upgrade(), settings_weak.upgrade()) {
            show_settings_window(&app, &settings, None);
        }
    });

    let app_weak = app.as_weak();
    app.on_quit_requested(move || {
        if let Err(error) = slint::quit_event_loop() {
            if let Some(app) = app_weak.upgrade() {
                app.set_error_message(format!("{error:#}").into());
            }
        }
    });

    let settings_weak = settings.as_weak();
    settings.on_close_requested(move || {
        if let Some(settings) = settings_weak.upgrade() {
            #[cfg(target_os = "macos")]
            normalize_settings_window(&settings);
            let _ = settings.hide();
        }
    });

    let settings_weak = settings.as_weak();
    settings.window().on_close_requested(move || {
        if let Some(settings) = settings_weak.upgrade() {
            #[cfg(target_os = "macos")]
            normalize_settings_window(&settings);
        }
        CloseRequestResponse::HideWindow
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    settings.on_apply_settings(move || {
        if let (Some(app), Some(settings)) = (app_weak.upgrade(), settings_weak.upgrade()) {
            apply_settings_to_app(&app, &settings);
        }
    });

    let app_weak = app.as_weak();
    settings.on_theme_changed(move |theme_index| {
        if let Some(app) = app_weak.upgrade() {
            app.set_theme_index(theme_index);
        }
    });

    let weak = app.as_weak();
    let state_for_edit = state.clone();
    app.on_search_edited(move |query| {
        if let Some(app) = weak.upgrade() {
            let snapshot = search_snapshot(&app, &state_for_edit, query.to_string());
            schedule_search(
                weak.clone(),
                state_for_edit.clone(),
                snapshot,
                Duration::from_millis(250),
            );
        }
    });

    let weak = app.as_weak();
    let state_for_submit = state.clone();
    app.on_search_submitted(move |query| {
        if let Some(app) = weak.upgrade() {
            let snapshot = search_snapshot(&app, &state_for_submit, query.to_string());
            schedule_search(
                weak.clone(),
                state_for_submit.clone(),
                snapshot,
                Duration::from_millis(0),
            );
        }
    });

    let weak = app.as_weak();
    let state_for_scope = state.clone();
    app.on_scope_changed(move |_| {
        if let Some(app) = weak.upgrade() {
            let snapshot =
                search_snapshot(&app, &state_for_scope, app.get_search_query().to_string());
            schedule_search(
                weak.clone(),
                state_for_scope.clone(),
                snapshot,
                Duration::from_millis(0),
            );
        }
    });

    let weak = app.as_weak();
    app.on_choose_import_file(move || {
        if let Some(path) = rfd::FileDialog::new()
            .add_filter(
                "Media and captions",
                &[
                    "vtt", "srt", "mp3", "mp4", "m4a", "mov", "mkv", "wav", "webm", "aac", "flac",
                    "ogg",
                ],
            )
            .add_filter("Captions", &["vtt", "srt"])
            .add_filter(
                "Audio and video",
                &[
                    "mp3", "mp4", "m4a", "mov", "mkv", "wav", "webm", "aac", "flac", "ogg",
                ],
            )
            .pick_file()
        {
            if let Some(app) = weak.upgrade() {
                app.set_import_input(path.to_string_lossy().to_string().into());
            }
        }
    });

    let weak = app.as_weak();
    let state_for_import = state.clone();
    app.on_run_import(move || {
        if let Some(app) = weak.upgrade() {
            let request = backend::ImportRequest {
                input: app.get_import_input().trim().to_string(),
                title: non_empty(app.get_import_title().to_string()),
                source_kind: None,
                source_url: None,
                language: non_empty(app.get_import_language().to_string()),
                refresh: Some(app.get_import_refresh()),
                limit: Some(app.get_import_limit().max(1) as usize),
                transcribe: Some(app.get_import_transcribe()),
                whisper_model: non_empty(app.get_whisper_model().to_string()),
                whisper_command: Some("whisper-cli".to_string()),
                ffmpeg_command: Some("ffmpeg".to_string()),
            };
            run_import(weak.clone(), state_for_import.clone(), request);
        }
    });

    let weak = app.as_weak();
    let state_for_refresh = state.clone();
    app.on_refresh_library(move || {
        load_library(weak.clone(), state_for_refresh.clone());
    });

    let weak = app.as_weak();
    let state_for_result = state.clone();
    app.on_select_result(move |segment_id, media_id, title, timestamp, snippet| {
        if let Some(app) = weak.upgrade() {
            app.set_selected_segment_id(segment_id);
            app.set_selected_media_id(media_id);
            app.set_selected_title(title);
            app.set_selected_timestamp(timestamp);
            app.set_selected_snippet(snippet);
            load_transcript(weak.clone(), state_for_result.clone(), media_id as i64);
        }
    });

    let weak = app.as_weak();
    let state_for_media = state.clone();
    app.on_select_media(move |media_id, title| {
        if let Some(app) = weak.upgrade() {
            app.set_selected_segment_id(0);
            app.set_selected_media_id(media_id);
            app.set_selected_title(title);
            app.set_selected_timestamp(SharedString::new());
            app.set_selected_snippet(SharedString::new());
            load_transcript(weak.clone(), state_for_media.clone(), media_id as i64);
        }
    });

    let weak = app.as_weak();
    app.on_open_selected(move || {
        if let Some(app) = weak.upgrade() {
            let segment_id = app.get_selected_segment_id();
            if segment_id > 0 {
                run_open_segment(weak.clone(), segment_id as i64);
            }
        }
    });

    let weak = app.as_weak();
    app.on_open_media(move |media_id| {
        if media_id > 0 {
            run_open_media(weak.clone(), media_id as i64);
        }
    });

    let weak = app.as_weak();
    app.on_export_selected(move || {
        if let Some(app) = weak.upgrade() {
            let media_id = app.get_selected_media_id();
            if media_id <= 0 {
                return;
            }
            let format = export_format(app.get_export_format_index());
            let title = if app.get_transcript_title().is_empty() {
                app.get_selected_title().to_string()
            } else {
                app.get_transcript_title().to_string()
            };
            let Some(path) = rfd::FileDialog::new()
                .set_file_name(format!("{}.{}", slugify(&title), extension_for(format)))
                .save_file()
            else {
                return;
            };
            run_export(
                weak.clone(),
                media_id as i64,
                format.to_string(),
                app.get_cleanup_enabled(),
                app.get_cleanup_command().to_string(),
                app.get_cleanup_args().to_string(),
                app.get_cleanup_model().to_string(),
                path,
            );
        }
    });
}

fn load_initial(weak: Weak<AppWindow>, settings_weak: Weak<SettingsWindow>, state: Arc<AppState>) {
    if let Some(app) = weak.upgrade() {
        app.set_library_busy(true);
        app.set_status_message("Loading library".into());
    }

    thread::spawn(move || {
        let status = backend::app_status();
        let semantic = backend::semantic_status();
        let library = backend::list_library();

        match (status, semantic, library) {
            (Ok(status), Ok(semantic), Ok(library)) => {
                let update = library_update(&library.media, &library.collections);
                let default_profile = semantic
                    .profiles
                    .iter()
                    .find(|profile| profile.is_default)
                    .or_else(|| semantic.profiles.first())
                    .map(|profile| profile.profile_key.clone())
                    .unwrap_or_default();
                let semantic_summary = semantic_summary(&semantic);

                {
                    let mut scopes = state.scope_collection_ids.lock().expect("scope lock");
                    *scopes = update.scope_ids.clone();
                }

                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_data_dir(status.data_dir.into());
                    app.set_database_path(status.db_path.into());
                    app.set_ytdlp_status(
                        tool_summary(status.ytdlp_available, status.ytdlp_version.as_deref())
                            .into(),
                    );
                    app.set_ffmpeg_status(
                        tool_summary(status.ffmpeg_available, status.ffmpeg_version.as_deref())
                            .into(),
                    );
                    app.set_semantic_status(semantic_summary.into());
                    app.set_semantic_profile(default_profile.into());
                    apply_library_update(&app, update);
                    app.set_error_message(SharedString::new());
                    app.set_status_message(SharedString::new());
                    app.set_library_busy(false);
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                    }
                });
            }
            (status, semantic, library) => {
                let message = status
                    .err()
                    .or_else(|| semantic.err())
                    .or_else(|| library.err())
                    .map(|error| format!("{error:#}"))
                    .unwrap_or_else(|| "failed to load app state".to_string());
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_error_message(message.into());
                    app.set_status_message(SharedString::new());
                    app.set_library_busy(false);
                });
            }
        }
    });
}

fn load_library(weak: Weak<AppWindow>, state: Arc<AppState>) {
    if let Some(app) = weak.upgrade() {
        app.set_library_busy(true);
        app.set_status_message("Refreshing library".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || match backend::list_library() {
        Ok(library) => {
            let update = library_update(&library.media, &library.collections);
            {
                let mut scopes = state.scope_collection_ids.lock().expect("scope lock");
                *scopes = update.scope_ids.clone();
            }
            let _ = weak.upgrade_in_event_loop(move |app| {
                apply_library_update(&app, update);
                app.set_status_message(SharedString::new());
                app.set_error_message(SharedString::new());
                app.set_library_busy(false);
            });
        }
        Err(error) => {
            let message = format!("{error:#}");
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_error_message(message.into());
                app.set_status_message(SharedString::new());
                app.set_library_busy(false);
            });
        }
    });
}

fn run_import(weak: Weak<AppWindow>, state: Arc<AppState>, request: backend::ImportRequest) {
    if request.input.trim().is_empty() {
        return;
    }

    if let Some(app) = weak.upgrade() {
        app.set_import_busy(true);
        app.set_status_message("Importing media".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || match backend::import_source(request) {
        Ok(response) => match backend::list_library() {
            Ok(library) => {
                let message = format_import_message(&response);
                let update = library_update(&library.media, &library.collections);
                {
                    let mut scopes = state.scope_collection_ids.lock().expect("scope lock");
                    *scopes = update.scope_ids.clone();
                }
                let _ = weak.upgrade_in_event_loop(move |app| {
                    apply_library_update(&app, update);
                    app.set_import_busy(false);
                    app.set_show_import_dialog(false);
                    app.set_status_message(message.into());
                    app.set_error_message(SharedString::new());
                    app.set_import_input(SharedString::new());
                    app.set_import_title(SharedString::new());
                    app.set_whisper_model(SharedString::new());
                });
            }
            Err(error) => {
                let message = format!("{error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_import_busy(false);
                    app.set_error_message(message.into());
                    app.set_status_message(SharedString::new());
                });
            }
        },
        Err(error) => {
            let message = format!("{error:#}");
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_import_busy(false);
                app.set_error_message(message.into());
                app.set_status_message(SharedString::new());
            });
        }
    });
}

fn schedule_search(
    weak: Weak<AppWindow>,
    state: Arc<AppState>,
    snapshot: SearchSnapshot,
    delay: Duration,
) {
    let generation = state.search_generation.fetch_add(1, Ordering::SeqCst) + 1;

    if snapshot.query.trim().is_empty() {
        if let Some(app) = weak.upgrade() {
            app.set_results(model(Vec::<ResultRowData>::new()));
            app.set_search_busy(false);
            app.set_status_message(SharedString::new());
            app.set_error_message(SharedString::new());
            app.set_selected_segment_id(0);
            app.set_selected_media_id(0);
            app.set_selected_title(SharedString::new());
            app.set_selected_timestamp(SharedString::new());
            app.set_selected_snippet(SharedString::new());
            app.set_transcript_text(SharedString::new());
            app.set_transcript_title(SharedString::new());
        }
        return;
    }

    if let Some(app) = weak.upgrade() {
        app.set_search_busy(true);
        app.set_status_message("Searching".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || {
        if !delay.is_zero() {
            thread::sleep(delay);
        }
        if state.search_generation.load(Ordering::SeqCst) != generation {
            return;
        }

        let response = backend::search(backend::SearchRequest {
            query: snapshot.query,
            mode: snapshot.mode,
            profile: snapshot.profile,
            explain: snapshot.explain,
            offline: snapshot.offline,
            media_id: None,
            collection_id: snapshot.collection_id,
            limit: 30,
        });

        if state.search_generation.load(Ordering::SeqCst) != generation {
            return;
        }

        match response {
            Ok(results) => {
                let first = results.first().cloned();
                let rows = result_rows(&results);
                let state_for_transcript = state.clone();
                let weak_for_transcript = weak.clone();
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state_for_transcript
                        .search_generation
                        .load(Ordering::SeqCst)
                        != generation
                    {
                        return;
                    }
                    app.set_results(model(rows));
                    app.set_search_busy(false);
                    app.set_status_message(SharedString::new());
                    app.set_error_message(SharedString::new());
                    if let Some(result) = first {
                        app.set_selected_segment_id(result.segment_id.0 as i32);
                        app.set_selected_media_id(result.media_id.0 as i32);
                        app.set_selected_title(result.title.clone().into());
                        app.set_selected_timestamp(result.timestamp.clone().into());
                        app.set_selected_snippet(clean_snippet(&result.snippet).into());
                        load_transcript(
                            weak_for_transcript,
                            state_for_transcript,
                            result.media_id.0,
                        );
                    } else {
                        app.set_selected_segment_id(0);
                        app.set_selected_media_id(0);
                        app.set_selected_title(SharedString::new());
                        app.set_selected_timestamp(SharedString::new());
                        app.set_selected_snippet(SharedString::new());
                        app.set_transcript_text(SharedString::new());
                        app.set_transcript_title(SharedString::new());
                    }
                });
            }
            Err(error) => {
                let message = format!("{error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_search_busy(false);
                    app.set_error_message(message.into());
                    app.set_status_message(SharedString::new());
                });
            }
        }
    });
}

fn load_transcript(weak: Weak<AppWindow>, state: Arc<AppState>, media_id: i64) {
    let generation = state.transcript_generation.fetch_add(1, Ordering::SeqCst) + 1;

    if let Some(app) = weak.upgrade() {
        app.set_transcript_busy(true);
        app.set_transcript_text(SharedString::new());
    }

    thread::spawn(move || {
        let response = backend::get_transcript(media_id);
        if state.transcript_generation.load(Ordering::SeqCst) != generation {
            return;
        }
        match response {
            Ok(transcript) => {
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state.transcript_generation.load(Ordering::SeqCst) != generation {
                        return;
                    }
                    app.set_transcript_title(transcript.title.into());
                    app.set_transcript_text(transcript.text.into());
                    app.set_transcript_busy(false);
                });
            }
            Err(error) => {
                let message = format!("{error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_error_message(message.into());
                    app.set_transcript_busy(false);
                });
            }
        }
    });
}

fn run_open_segment(weak: Weak<AppWindow>, segment_id: i64) {
    if let Some(app) = weak.upgrade() {
        app.set_status_message("Opening result".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || match backend::open_segment(segment_id) {
        Ok(response) => {
            let message = format!("Opened {} at {}", response.target, response.timestamp);
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_status_message(message.into());
            });
        }
        Err(error) => {
            let message = format!("{error:#}");
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_error_message(message.into());
                app.set_status_message(SharedString::new());
            });
        }
    });
}

fn run_open_media(weak: Weak<AppWindow>, media_id: i64) {
    if let Some(app) = weak.upgrade() {
        app.set_status_message("Opening media".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || match backend::open_media(media_id, "00:00") {
        Ok(response) => {
            let message = format!("Opened {} at {}", response.target, response.timestamp);
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_status_message(message.into());
            });
        }
        Err(error) => {
            let message = format!("{error:#}");
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_error_message(message.into());
                app.set_status_message(SharedString::new());
            });
        }
    });
}

fn run_export(
    weak: Weak<AppWindow>,
    media_id: i64,
    format: String,
    cleanup_enabled: bool,
    cleanup_command: String,
    cleanup_args: String,
    cleanup_model: String,
    path: std::path::PathBuf,
) {
    if let Some(app) = weak.upgrade() {
        app.set_status_message("Exporting transcript".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || {
        let cleanup_command = cleanup_enabled.then(|| cleanup_command).and_then(non_empty);
        let cleanup_model = cleanup_enabled.then(|| cleanup_model).and_then(non_empty);
        let cleanup_args = if cleanup_enabled {
            split_args(&cleanup_args)
        } else {
            Vec::new()
        };
        let result = backend::render_transcript_format(
            media_id,
            &format,
            cleanup_command,
            cleanup_args,
            cleanup_model,
        )
        .and_then(|content| {
            std::fs::write(&path, content)
                .map(|_| path)
                .map_err(anyhow::Error::from)
        });

        match result {
            Ok(path) => {
                let message = format!("Exported {}", path.display());
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_status_message(message.into());
                    app.set_error_message(SharedString::new());
                });
            }
            Err(error) => {
                let message = format!("{error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_error_message(message.into());
                    app.set_status_message(SharedString::new());
                });
            }
        }
    });
}

fn search_snapshot(app: &AppWindow, state: &AppState, query: String) -> SearchSnapshot {
    let mode = mode_from_index(app.get_search_mode_index());
    let profile = if matches!(mode.as_str(), "semantic" | "hybrid") {
        non_empty(app.get_semantic_profile().to_string())
    } else {
        None
    };
    let collection_id = state
        .scope_collection_ids
        .lock()
        .expect("scope lock")
        .get(app.get_scope_index().max(0) as usize)
        .copied()
        .flatten();

    SearchSnapshot {
        query,
        mode,
        profile,
        explain: app.get_explain_search(),
        offline: app.get_offline_search(),
        collection_id,
    }
}

fn apply_library_update(app: &AppWindow, update: LibraryUpdate) {
    app.set_media(model(update.media_rows));
    app.set_collections(model(update.collection_rows));
    app.set_scope_options(model(update.scope_labels));
    if app.get_scope_index() < 0 || app.get_scope_index() as usize >= update.scope_ids.len() {
        app.set_scope_index(0);
    }
    app.set_media_count(update.media_count.into());
}

fn set_empty_models(app: &AppWindow) {
    app.set_results(model(Vec::<ResultRowData>::new()));
    app.set_media(model(Vec::<MediaRowData>::new()));
    app.set_collections(model(Vec::<CollectionRowData>::new()));
    app.set_scope_options(model(vec![SharedString::from("All indexed media")]));
}

fn sync_settings_from_app(app: &AppWindow, settings: &SettingsWindow) {
    settings.set_theme_index(app.get_theme_index());
    settings.set_search_mode_index(app.get_search_mode_index());
    settings.set_semantic_profile(app.get_semantic_profile());
    settings.set_explain_search(app.get_explain_search());
    settings.set_offline_search(app.get_offline_search());
    settings.set_export_format_index(app.get_export_format_index());
    settings.set_cleanup_enabled(app.get_cleanup_enabled());
    settings.set_cleanup_command(app.get_cleanup_command());
    settings.set_cleanup_args(app.get_cleanup_args());
    settings.set_cleanup_model(app.get_cleanup_model());
    settings.set_database_path(app.get_database_path());
    settings.set_data_dir(app.get_data_dir());
    settings.set_ytdlp_status(app.get_ytdlp_status());
    settings.set_ffmpeg_status(app.get_ffmpeg_status());
    settings.set_semantic_status(app.get_semantic_status());
}

fn apply_settings_to_app(app: &AppWindow, settings: &SettingsWindow) {
    app.set_theme_index(settings.get_theme_index());
    app.set_search_mode_index(settings.get_search_mode_index());
    app.set_semantic_profile(settings.get_semantic_profile());
    app.set_explain_search(settings.get_explain_search());
    app.set_offline_search(settings.get_offline_search());
    app.set_export_format_index(settings.get_export_format_index());
    app.set_cleanup_enabled(settings.get_cleanup_enabled());
    app.set_cleanup_command(settings.get_cleanup_command());
    app.set_cleanup_args(settings.get_cleanup_args());
    app.set_cleanup_model(settings.get_cleanup_model());
}

fn library_update(media: &[MediaSummary], collections: &[CollectionSummary]) -> LibraryUpdate {
    let media_rows = media
        .iter()
        .map(|item| MediaRowData {
            media_id: item.id.0 as i32,
            title: item.title.clone().into(),
            meta: media_meta(item).into(),
        })
        .collect();
    let collection_rows = collections
        .iter()
        .map(|collection| CollectionRowData {
            collection_id: collection.id.0 as i32,
            title: collection.title.clone().into(),
            meta: collection.kind.clone().into(),
        })
        .collect();
    let mut scope_labels = vec![SharedString::from("All indexed media")];
    let mut scope_ids = vec![None];
    for collection in collections {
        scope_labels.push(collection.title.clone().into());
        scope_ids.push(Some(collection.id.0));
    }

    LibraryUpdate {
        media_rows,
        collection_rows,
        scope_labels,
        scope_ids,
        media_count: match media.len() {
            0 => "0 media indexed".to_string(),
            1 => "1 media indexed".to_string(),
            count => format!("{count} media indexed"),
        },
    }
}

fn result_rows(results: &[SearchResult]) -> Vec<ResultRowData> {
    results
        .iter()
        .map(|result| ResultRowData {
            segment_id: result.segment_id.0 as i32,
            media_id: result.media_id.0 as i32,
            title: result.title.clone().into(),
            timestamp: result.timestamp.clone().into(),
            snippet: clean_snippet(&result.snippet).into(),
            meta: result_meta(result).into(),
            score: format!("{:.2}", result.score).into(),
        })
        .collect()
}

fn result_meta(result: &SearchResult) -> String {
    let mut parts = vec![
        format!("media:{}", result.media_id.0),
        format!("segment:{}", result.segment_id.0),
    ];
    if let Some(author) = &result.author {
        parts.push(author.clone());
    }
    if !result.collection_titles.is_empty() {
        parts.push(result.collection_titles.join(", "));
    }
    parts.join(" · ")
}

fn media_meta(item: &MediaSummary) -> String {
    let mut parts = vec![item.source_kind.clone()];
    if let Some(duration) = item.duration_ms {
        parts.push(duration.format_display());
    }
    if let Some(author) = &item.author {
        parts.push(author.clone());
    }
    parts.join(" · ")
}

fn clean_snippet(snippet: &str) -> String {
    snippet.replace("[[", "").replace("]]", "")
}

fn format_import_message(response: &backend::ImportResponse) -> String {
    match response {
        backend::ImportResponse::Media {
            media_id,
            cue_count,
            segment_count,
            indexed,
            ..
        } => {
            let index_status = if *indexed { "indexed" } else { "not indexed" };
            format!("Media {media_id}: {cue_count} cues, {segment_count} segments, {index_status}")
        }
        backend::ImportResponse::Playlist {
            title,
            imported_count,
            skipped_count,
            failed_count,
            ..
        } => format!(
            "{title}: {imported_count} imported, {skipped_count} skipped, {failed_count} failed"
        ),
    }
}

fn semantic_summary(status: &backend::SemanticStatusResponse) -> String {
    if !status.compiled {
        return "Not compiled".to_string();
    }
    if status.profile_count == 0 {
        return "Compiled, no profiles".to_string();
    }
    format!(
        "{} profiles, {} retrieval docs",
        status.profile_count, status.retrieval_doc_count
    )
}

fn tool_summary(available: bool, version: Option<&str>) -> String {
    if available {
        version.unwrap_or("available").to_string()
    } else {
        "Unavailable".to_string()
    }
}

fn mode_from_index(index: i32) -> String {
    match index {
        1 => "lexical",
        2 => "phrase",
        3 => "terms",
        4 => "semantic",
        5 => "hybrid",
        _ => "auto",
    }
    .to_string()
}

fn export_format(index: i32) -> &'static str {
    match index {
        1 => "text",
        2 => "json",
        3 => "vtt",
        4 => "srt",
        _ => "markdown",
    }
}

fn extension_for(format: &str) -> &str {
    match format {
        "text" => "txt",
        other => other,
    }
}

fn split_args(value: &str) -> Vec<String> {
    value
        .split_whitespace()
        .map(str::trim)
        .filter(|part| !part.is_empty())
        .map(ToOwned::to_owned)
        .collect()
}

fn non_empty(value: String) -> Option<String> {
    let value = value.trim().to_string();
    (!value.is_empty()).then_some(value)
}

fn slugify(value: &str) -> String {
    let slug = value
        .to_ascii_lowercase()
        .chars()
        .map(|ch| if ch.is_ascii_alphanumeric() { ch } else { '-' })
        .collect::<String>()
        .split('-')
        .filter(|part| !part.is_empty())
        .collect::<Vec<_>>()
        .join("-");

    if slug.is_empty() {
        "transcript".to_string()
    } else {
        slug.chars().take(80).collect()
    }
}

fn model<T: Clone + 'static>(items: Vec<T>) -> ModelRc<T> {
    ModelRc::from(Rc::new(VecModel::from(items)))
}
