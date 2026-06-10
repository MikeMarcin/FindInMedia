#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod backend;
mod diagnostics;

use anyhow::Result;
use copypasta::{ClipboardContext, ClipboardProvider};
use diagnostics::DiagnosticLogFieldValue as LogField;
use fim_core::{CollectionSummary, MediaSummary, SearchResult, TimeMs};
use slint::winit_030::{
    winit::{
        event::{ElementState, WindowEvent},
        keyboard::NamedKey,
    },
    EventResult, WinitWindowAccessor,
};
use slint::{CloseRequestResponse, ComponentHandle, ModelRc, SharedString, VecModel, Weak};
use std::cell::RefCell;
use std::rc::Rc;
#[cfg(target_os = "macos")]
use std::sync::OnceLock;
use std::sync::{
    atomic::{AtomicBool, AtomicU64, Ordering},
    Arc, Mutex,
};
use std::thread;
use std::time::Duration;
#[cfg(target_os = "macos")]
use wry::WebViewExtMacOS;
use wry::{
    dpi::{LogicalPosition, LogicalSize},
    http::{
        header::{ORIGIN, REFERER},
        HeaderMap, HeaderValue,
    },
    Rect, WebView, WebViewBuilder,
};

slint::include_modules!();

#[cfg(target_os = "macos")]
const NATIVE_MENU_ABOUT_ID: &str = "findinmedia.about";
#[cfg(target_os = "macos")]
const NATIVE_MENU_SETTINGS_ID: &str = "findinmedia.settings";
#[cfg(target_os = "macos")]
const NATIVE_MENU_CUT_ID: &str = "findinmedia.edit.cut";
#[cfg(target_os = "macos")]
const NATIVE_MENU_COPY_ID: &str = "findinmedia.edit.copy";
#[cfg(target_os = "macos")]
const NATIVE_MENU_PASTE_ID: &str = "findinmedia.edit.paste";
#[cfg(target_os = "macos")]
const NATIVE_MENU_SELECT_ALL_ID: &str = "findinmedia.edit.select_all";
#[cfg(target_os = "macos")]
type NativeMenuTargets = Option<(Weak<AppWindow>, Weak<SettingsWindow>, Weak<AboutWindow>)>;
#[cfg(target_os = "macos")]
static NATIVE_MENU_TARGETS: OnceLock<Mutex<NativeMenuTargets>> = OnceLock::new();

const YOUTUBE_EMBED_ORIGIN: &str = "https://com.findinmedia.findinmedia";
const YOUTUBE_EMBED_ORIGIN_ENCODED: &str = "https%3A%2F%2Fcom.findinmedia.findinmedia";
const YOUTUBE_EMBED_REFERER: &str = "https://com.findinmedia.findinmedia/";
const GAME_CORE_TECH_URL: &str = "https://gamecoretech.com/";
const FINDINMEDIA_REPOSITORY_URL: &str = "https://github.com/jaeger/FindInMedia";

#[derive(Default)]
struct AppState {
    search_generation: AtomicU64,
    import_generation: AtomicU64,
    semantic_generation: AtomicU64,
    transcript_generation: AtomicU64,
    clip_context_generation: AtomicU64,
    library_answer_generation: AtomicU64,
    import_cancel_requested: Mutex<Option<Arc<AtomicBool>>>,
    scope_collection_ids: Mutex<Vec<Option<i64>>>,
    library_answer_citations: Mutex<Vec<backend::LibraryAnswerCitation>>,
}

#[derive(Clone)]
struct SearchSnapshot {
    query: String,
    mode: String,
    profile: Option<String>,
    explain: bool,
    offline: bool,
    collection_id: Option<i64>,
    open_context_seconds: i32,
}

#[derive(Clone)]
struct LibraryUpdate {
    media_rows: Vec<MediaRowData>,
    collection_rows: Vec<CollectionRowData>,
    scope_labels: Vec<SharedString>,
    scope_ids: Vec<Option<i64>>,
    media_count: String,
}

#[derive(Clone, Copy)]
enum SemanticRefreshTrigger {
    Startup,
    Import,
    Manual,
}

impl SemanticRefreshTrigger {
    fn started_event(self) -> &'static str {
        match self {
            Self::Startup => "semantic.startupRefreshStarted",
            Self::Import => "semantic.importRefreshStarted",
            Self::Manual => "semantic.manualRefreshStarted",
        }
    }

    fn finished_event(self) -> &'static str {
        match self {
            Self::Startup => "semantic.startupRefreshFinished",
            Self::Import => "semantic.importRefreshFinished",
            Self::Manual => "semantic.manualRefreshFinished",
        }
    }

    fn skipped_event(self) -> &'static str {
        match self {
            Self::Startup => "semantic.startupRefreshSkipped",
            Self::Import => "semantic.importRefreshSkipped",
            Self::Manual => "semantic.manualRefreshSkipped",
        }
    }

    fn failed_event(self) -> &'static str {
        match self {
            Self::Startup => "semantic.startupRefreshFailed",
            Self::Import => "semantic.importRefreshFailed",
            Self::Manual => "semantic.manualRefreshFailed",
        }
    }

    fn working_message(self) -> &'static str {
        match self {
            Self::Startup => "Updating semantic index",
            Self::Import => "Refreshing semantic index",
            Self::Manual => "Updating semantic index",
        }
    }
}

#[derive(Default)]
struct VideoEmbedController {
    current_url: Option<String>,
    webview: Option<WebView>,
}

impl VideoEmbedController {
    fn clear(&mut self) {
        self.webview = None;
        self.current_url = None;
    }

    fn sync(&mut self, app: &AppWindow) -> Result<()> {
        let url = app.get_active_embed_url().to_string();
        let Some(bounds) = video_host_bounds(app) else {
            self.clear();
            return Ok(());
        };
        let host_visible = video_host_visible_in_viewport(app);
        if !app.get_video_host_active() || !host_visible || url.trim().is_empty() {
            #[cfg(debug_assertions)]
            if env_flag("FINDINMEDIA_DEBUG_LOG_VIDEO") {
                eprintln!(
                    "video sync clear active={} visible={} url_empty={} host=({}, {}, {}, {}) viewport=({}, {}, {}, {}) scroll={}",
                    app.get_video_host_active(),
                    host_visible,
                    url.trim().is_empty(),
                    app.get_video_host_x(),
                    app.get_video_host_y(),
                    app.get_video_host_width(),
                    app.get_video_host_height(),
                    app.get_results_viewport_window_x(),
                    app.get_results_viewport_window_y(),
                    app.get_results_viewport_window_width(),
                    app.get_results_viewport_window_height(),
                    app.get_results_viewport_y()
                );
            }
            self.clear();
            return Ok(());
        }

        #[cfg(debug_assertions)]
        if env_flag("FINDINMEDIA_DEBUG_LOG_VIDEO") {
            eprintln!(
                "video sync active url={} host=({}, {}, {}, {}) viewport=({}, {}, {}, {}) scroll={} selected={} expanded={}",
                url,
                app.get_video_host_x(),
                app.get_video_host_y(),
                app.get_video_host_width(),
                app.get_video_host_height(),
                app.get_results_viewport_window_x(),
                app.get_results_viewport_window_y(),
                app.get_results_viewport_window_width(),
                app.get_results_viewport_window_height(),
                app.get_results_viewport_y(),
                app.get_selected_segment_id(),
                app.get_expanded_result_index()
            );
        }

        if self.current_url.as_deref() != Some(url.as_str()) || self.webview.is_none() {
            self.clear();
            let created = app.window().with_winit_window(|window| {
                WebViewBuilder::new()
                    .with_url_and_headers(&url, youtube_embed_headers())
                    .with_bounds(bounds)
                    .build_as_child(window)
            });
            match created {
                Some(Ok(webview)) => {
                    style_video_webview(&webview);
                    self.current_url = Some(url);
                    self.webview = Some(webview);
                }
                Some(Err(error)) => return Err(error.into()),
                None => return Ok(()),
            }
        } else if let Some(webview) = &self.webview {
            webview.set_bounds(bounds)?;
        }

        Ok(())
    }
}

#[cfg(target_os = "macos")]
fn style_video_webview(webview: &WebView) {
    use objc2_app_kit::NSColor;

    let native_view = webview.webview();
    native_view.setWantsLayer(true);
    if let Some(layer) = native_view.layer() {
        let border_color = NSColor::colorWithSRGBRed_green_blue_alpha(0.78, 0.78, 0.78, 0.72);
        layer.setMasksToBounds(true);
        layer.setCornerRadius(4.0);
        layer.setBorderWidth(1.0);
        layer.setBorderColor(Some(&border_color.CGColor()));
    }
}

#[cfg(not(target_os = "macos"))]
fn style_video_webview(_webview: &WebView) {}

fn youtube_embed_headers() -> HeaderMap {
    let mut headers = HeaderMap::new();
    headers.insert(REFERER, HeaderValue::from_static(YOUTUBE_EMBED_REFERER));
    headers.insert(ORIGIN, HeaderValue::from_static(YOUTUBE_EMBED_ORIGIN));
    headers
}

fn is_escape_key_press(event: &WindowEvent) -> bool {
    match event {
        WindowEvent::KeyboardInput { event, .. } => {
            event.state == ElementState::Pressed && event.logical_key == NamedKey::Escape
        }
        _ => false,
    }
}

fn main() -> Result<()> {
    let log_dir = diagnostics::configure_default();
    diagnostics::install_panic_hook();
    diagnostics::info(
        "app",
        "app.launch",
        diagnostics::fields([
            (
                "appVersion",
                LogField::public_string(env!("CARGO_PKG_VERSION")),
            ),
            (
                "processIdentifier",
                LogField::public_u64(u64::from(std::process::id())),
            ),
            (
                "logDirectory",
                LogField::path(
                    log_dir
                        .as_ref()
                        .map(|path| path.to_string_lossy().into_owned())
                        .unwrap_or_else(|| "unconfigured".to_string()),
                ),
            ),
        ]),
    );

    let result = run_app();
    match &result {
        Ok(()) => diagnostics::info("app", "app.terminate", diagnostics::no_fields()),
        Err(error) => diagnostics::error(
            "app",
            "app.exitError",
            diagnostics::fields([("error", LogField::error(format!("{error:#}")))]),
        ),
    }
    diagnostics::shared().flush();
    result
}

fn run_app() -> Result<()> {
    diagnostics::info(
        "app",
        "app.startupPhase",
        diagnostics::fields([("phase", LogField::public_string("nativeMenu"))]),
    );
    #[cfg(target_os = "macos")]
    prepare_native_menu_event_handler();
    #[cfg(target_os = "macos")]
    select_winit_backend_without_default_menu()?;

    diagnostics::info(
        "app",
        "app.startupPhase",
        diagnostics::fields([("phase", LogField::public_string("windows"))]),
    );
    let app = AppWindow::new()?;
    let settings = SettingsWindow::new()?;
    #[cfg(target_os = "macos")]
    let about = {
        let about = AboutWindow::new()?;
        about.set_app_version(env!("CARGO_PKG_VERSION").into());
        about
            .window()
            .on_close_requested(|| CloseRequestResponse::HideWindow);
        about
    };
    let state = Arc::new(AppState::default());
    let video_controller = Rc::new(RefCell::new(VideoEmbedController::default()));

    diagnostics::info(
        "app",
        "app.startupPhase",
        diagnostics::fields([("phase", LogField::public_string("callbacks"))]),
    );
    apply_theme_override(&app);
    #[cfg(target_os = "macos")]
    wire_about_callbacks(&app, &about);
    settings.set_theme_index(app.get_theme_index());
    sync_settings_from_app(&app, &settings);
    set_empty_models(&app);
    wire_callbacks(&app, &settings, state.clone(), video_controller);
    load_initial(app.as_weak(), settings.as_weak(), state.clone());
    #[cfg(debug_assertions)]
    schedule_debug_launch(app.as_weak(), state);
    #[cfg(target_os = "macos")]
    set_native_menu_targets(app.as_weak(), settings.as_weak(), about.as_weak());
    #[cfg(target_os = "macos")]
    let _native_menu = install_native_app_menu()?;

    diagnostics::info(
        "app",
        "app.startupPhase",
        diagnostics::fields([("phase", LogField::public_string("eventLoop"))]),
    );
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

fn video_host_bounds(app: &AppWindow) -> Option<Rect> {
    let x = f64::from(app.get_video_host_x());
    let y = f64::from(app.get_video_host_y());
    let width = f64::from(app.get_video_host_width());
    let height = f64::from(app.get_video_host_height());
    if [x, y, width, height]
        .into_iter()
        .any(|value| !value.is_finite())
        || width <= 1.0
        || height <= 1.0
    {
        return None;
    }

    Some(Rect {
        position: LogicalPosition::new(x.max(0.0), y.max(0.0)).into(),
        size: LogicalSize::new(width.max(1.0), height.max(1.0)).into(),
    })
}

fn video_host_visible_in_viewport(app: &AppWindow) -> bool {
    rect_fully_contains(
        FloatRect::new(
            app.get_video_host_x(),
            app.get_video_host_y(),
            app.get_video_host_width(),
            app.get_video_host_height(),
        ),
        FloatRect::new(
            app.get_results_viewport_window_x(),
            app.get_results_viewport_window_y(),
            app.get_results_viewport_window_width(),
            app.get_results_viewport_window_height(),
        ),
    )
}

#[derive(Debug, Clone, Copy)]
struct FloatRect {
    x: f32,
    y: f32,
    width: f32,
    height: f32,
}

impl FloatRect {
    fn new(x: f32, y: f32, width: f32, height: f32) -> Self {
        Self {
            x,
            y,
            width,
            height,
        }
    }
}

fn rect_fully_contains(inner: FloatRect, outer: FloatRect) -> bool {
    [
        inner.x,
        inner.y,
        inner.width,
        inner.height,
        outer.x,
        outer.y,
        outer.width,
        outer.height,
    ]
    .into_iter()
    .all(f32::is_finite)
        && inner.width > 1.0
        && inner.height > 1.0
        && outer.width > 1.0
        && outer.height > 1.0
        && inner.x >= outer.x
        && inner.y >= outer.y
        && inner.x + inner.width <= outer.x + outer.width
        && inner.y + inner.height <= outer.y + outer.height
}

fn sync_video_embed(app: &AppWindow, controller: &Rc<RefCell<VideoEmbedController>>) {
    if let Err(error) = controller.borrow_mut().sync(app) {
        diagnostics::warning(
            "video",
            "video.embedSyncFailed",
            diagnostics::fields([
                ("error", LogField::error(format!("{error:#}"))),
                (
                    "selectedSegmentId",
                    LogField::public_i64(i64::from(app.get_selected_segment_id())),
                ),
                (
                    "activeEmbedUrl",
                    LogField::private(app.get_active_embed_url().to_string()),
                ),
            ]),
        );
        app.set_error_message(format!("Video embed failed: {error:#}").into());
    }
}

fn sync_video_embed_deferred(app: &AppWindow, controller: Rc<RefCell<VideoEmbedController>>) {
    let weak = app.as_weak();
    // Avoid mutating the native child WebView while winit is dispatching mouse events.
    slint::Timer::single_shot(Duration::from_millis(0), move || {
        if let Some(app) = weak.upgrade() {
            sync_video_embed(&app, &controller);
        }
    });
}

fn reset_video_host_geometry(app: &AppWindow) {
    app.set_video_host_x(-1.0);
    app.set_video_host_y(-1.0);
    app.set_video_host_width(0.0);
    app.set_video_host_height(0.0);
}

fn clear_selected_result(app: &AppWindow) {
    app.set_selected_segment_id(0);
    app.set_selected_media_id(0);
    app.set_selected_title(SharedString::new());
    app.set_selected_timestamp(SharedString::new());
    app.set_selected_open_timestamp(SharedString::new());
    app.set_selected_url(SharedString::new());
    app.set_selected_chapter_title(SharedString::new());
    app.set_selected_chapter_timestamp(SharedString::new());
    app.set_selected_chapter_url(SharedString::new());
    app.set_selected_snippet(SharedString::new());
    app.set_expanded_result_index(-1);
    app.set_expanded_answer_detail_row_index(-1);
    app.set_expanded_answer_detail_segment_id(0);
    app.set_active_embed_url(SharedString::new());
    app.set_transcript_busy(false);
    app.set_transcript_rows(model(Vec::<TranscriptRowData>::new()));
    app.set_transcript_title(SharedString::new());
    app.set_clip_context_busy(false);
    app.set_clip_context_answer(SharedString::new());
    app.set_clip_context_model(SharedString::new());
}

fn clear_library_answer(app: &AppWindow) {
    app.set_library_answer(SharedString::new());
    app.set_library_answer_model(SharedString::new());
    app.set_library_answer_busy(false);
    app.set_library_answer_weak_evidence(false);
    app.set_library_answer_citation_summary(SharedString::new());
    app.set_library_answer_citations(model(Vec::<AnswerCitationRowData>::new()));
    app.set_library_answer_detail_rows(model(Vec::<AnswerDetailRowData>::new()));
    app.set_expanded_answer_detail_row_index(-1);
    app.set_expanded_answer_detail_segment_id(0);
    app.set_answer_detail_viewport_y(0.0);
}

#[cfg(target_os = "macos")]
struct NativeAppMenu {
    _menu: muda::Menu,
}

#[cfg(target_os = "macos")]
#[derive(Clone, Copy)]
enum NativeMenuAction {
    About,
    Settings(Option<i32>),
    Edit(NativeEditAction),
}

#[cfg(target_os = "macos")]
#[derive(Clone, Copy)]
enum NativeEditAction {
    Cut,
    Copy,
    Paste,
    SelectAll,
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
fn native_menu_targets() -> &'static Mutex<NativeMenuTargets> {
    NATIVE_MENU_TARGETS.get_or_init(|| Mutex::new(None))
}

#[cfg(target_os = "macos")]
fn prepare_native_menu_event_handler() {
    let _ = native_menu_targets();
    muda::MenuEvent::set_event_handler(Some(|event: muda::MenuEvent| {
        let action = match event.id().as_ref() {
            NATIVE_MENU_ABOUT_ID => Some(NativeMenuAction::About),
            NATIVE_MENU_SETTINGS_ID => Some(NativeMenuAction::Settings(None)),
            NATIVE_MENU_CUT_ID => Some(NativeMenuAction::Edit(NativeEditAction::Cut)),
            NATIVE_MENU_COPY_ID => Some(NativeMenuAction::Edit(NativeEditAction::Copy)),
            NATIVE_MENU_PASTE_ID => Some(NativeMenuAction::Edit(NativeEditAction::Paste)),
            NATIVE_MENU_SELECT_ALL_ID => Some(NativeMenuAction::Edit(NativeEditAction::SelectAll)),
            _ => None,
        };
        let Some(action) = action else {
            return;
        };

        let _ = slint::invoke_from_event_loop(move || {
            let targets = native_menu_targets()
                .lock()
                .ok()
                .and_then(|guard| guard.clone());
            let Some((app_weak, settings_weak, about_weak)) = targets else {
                return;
            };
            let Some(app) = app_weak.upgrade() else {
                return;
            };
            match action {
                NativeMenuAction::About => {
                    if let Some(about) = about_weak.upgrade() {
                        show_about_window(&app, &about);
                    }
                }
                NativeMenuAction::Settings(section) => {
                    if let Some(settings) = settings_weak.upgrade() {
                        show_settings_window(&app, &settings, section);
                    }
                }
                NativeMenuAction::Edit(edit_action) => {
                    handle_native_edit_action(&app, edit_action);
                }
            }
        });
    }));
}

#[cfg(target_os = "macos")]
fn handle_native_edit_action(app: &AppWindow, action: NativeEditAction) {
    if matches!(action, NativeEditAction::Copy) && !app.get_text_input_focused() {
        copy_selected_url(app);
        return;
    }

    app.set_edit_command_action(match action {
        NativeEditAction::Cut => 1,
        NativeEditAction::Copy => 2,
        NativeEditAction::Paste => 3,
        NativeEditAction::SelectAll => 4,
    });
    let next_sequence = app.get_edit_command_sequence().wrapping_add(1).max(1);
    app.set_edit_command_sequence(next_sequence);
}

#[cfg(target_os = "macos")]
fn set_native_menu_targets(
    app: Weak<AppWindow>,
    settings: Weak<SettingsWindow>,
    about: Weak<AboutWindow>,
) {
    if let Ok(mut targets) = native_menu_targets().lock() {
        *targets = Some((app, settings, about));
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
    let cut = MenuItem::with_id(
        NATIVE_MENU_CUT_ID,
        "Cut",
        true,
        Some(Accelerator::new(Some(CMD_OR_CTRL), Code::KeyX)),
    );
    let copy = MenuItem::with_id(
        NATIVE_MENU_COPY_ID,
        "Copy",
        true,
        Some(Accelerator::new(Some(CMD_OR_CTRL), Code::KeyC)),
    );
    let paste = MenuItem::with_id(
        NATIVE_MENU_PASTE_ID,
        "Paste",
        true,
        Some(Accelerator::new(Some(CMD_OR_CTRL), Code::KeyV)),
    );
    let select_all = MenuItem::with_id(
        NATIVE_MENU_SELECT_ALL_ID,
        "Select All",
        true,
        Some(Accelerator::new(Some(CMD_OR_CTRL), Code::KeyA)),
    );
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
    settings.set_settings_message(SharedString::new());
    settings.set_settings_message_is_error(false);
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
fn show_about_window(app: &AppWindow, about: &AboutWindow) {
    if let Err(error) = about.show() {
        app.set_error_message(format!("{error:#}").into());
    }
    schedule_raise_about_window(about.as_weak());
}

#[cfg(target_os = "macos")]
fn schedule_raise_about_window(about_weak: Weak<AboutWindow>) {
    focus_about_window(&about_weak);
    for delay_ms in [50, 150, 300] {
        let weak = about_weak.clone();
        slint::Timer::single_shot(Duration::from_millis(delay_ms), move || {
            focus_about_window(&weak);
        });
    }
}

#[cfg(target_os = "macos")]
fn focus_about_window(about_weak: &Weak<AboutWindow>) {
    let Some(about) = about_weak.upgrade() else {
        return;
    };
    let _ = about.window().with_winit_window(|window| {
        window.set_visible(true);
        window.set_minimized(false);
        window.focus_window();
    });
    about.window().request_redraw();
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
        window.focus_window();
    });
    settings.window().request_redraw();
}

#[cfg(target_os = "macos")]
fn wire_about_callbacks(app: &AppWindow, about: &AboutWindow) {
    let about_weak = about.as_weak();
    about.window().on_winit_window_event(move |_, event| {
        if is_escape_key_press(event) {
            if let Some(about) = about_weak.upgrade() {
                let _ = about.hide();
            }
            return EventResult::PreventDefault;
        }
        EventResult::Propagate
    });

    let weak = app.as_weak();
    about.on_open_game_core_tech_website(move || {
        open_about_url(weak.clone(), GAME_CORE_TECH_URL, "Game Core Tech");
    });

    let weak = app.as_weak();
    about.on_open_project_repository(move || {
        open_about_url(
            weak.clone(),
            FINDINMEDIA_REPOSITORY_URL,
            "FindInMedia repository",
        );
    });
}

#[cfg(target_os = "macos")]
fn open_about_url(weak: Weak<AppWindow>, url: &'static str, label: &'static str) {
    thread::spawn(move || match backend::open_external_url(url) {
        Ok(()) => {
            diagnostics::info(
                "app",
                "app.externalUrlOpened",
                diagnostics::fields([
                    ("label", LogField::public_string(label)),
                    ("url", LogField::public_string(url)),
                ]),
            );
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_status_message(format!("Opened {label}").into());
                app.set_error_message(SharedString::new());
            });
        }
        Err(error) => {
            diagnostics::warning(
                "app",
                "app.externalUrlOpenFailed",
                diagnostics::fields([
                    ("label", LogField::public_string(label)),
                    ("url", LogField::public_string(url)),
                    ("error", LogField::error(format!("{error:#}"))),
                ]),
            );
            let message = format!("Failed to open {label}: {error:#}");
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_error_message(message.into());
                app.set_status_message(SharedString::new());
            });
        }
    });
}

fn wire_callbacks(
    app: &AppWindow,
    settings: &SettingsWindow,
    state: Arc<AppState>,
    video_controller: Rc<RefCell<VideoEmbedController>>,
) {
    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    app.on_open_settings(move || {
        if let (Some(app), Some(settings)) = (app_weak.upgrade(), settings_weak.upgrade()) {
            show_settings_window(&app, &settings, None);
        }
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    let state_for_semantic = state.clone();
    app.on_setup_semantic_index(move || {
        run_semantic_index_action(
            app_weak.clone(),
            settings_weak.clone(),
            state_for_semantic.clone(),
        );
    });

    let app_weak = app.as_weak();
    app.on_dismiss_semantic_setup_suggestion(move || {
        dismiss_semantic_setup_suggestion(app_weak.clone());
    });

    let app_weak = app.as_weak();
    app.on_quit_requested(move || {
        diagnostics::info("app", "app.quitRequested", diagnostics::no_fields());
        if let Err(error) = slint::quit_event_loop() {
            diagnostics::error(
                "app",
                "app.quitFailed",
                diagnostics::fields([("error", LogField::error(format!("{error:#}")))]),
            );
            if let Some(app) = app_weak.upgrade() {
                app.set_error_message(format!("{error:#}").into());
            }
        }
    });

    let weak = app.as_weak();
    let controller_for_video_host = video_controller.clone();
    app.on_video_host_changed(move || {
        if let Some(app) = weak.upgrade() {
            sync_video_embed_deferred(&app, controller_for_video_host.clone());
        }
    });

    let weak = app.as_weak();
    let controller_for_collapse = video_controller.clone();
    app.on_collapse_result(move || {
        if let Some(app) = weak.upgrade() {
            clear_selected_result(&app);
            sync_video_embed_deferred(&app, controller_for_collapse.clone());
        }
    });

    let weak = app.as_weak();
    let controller_for_window = video_controller.clone();
    app.window().on_winit_window_event(move |_, event| {
        if is_escape_key_press(event) {
            if let Some(app) = weak.upgrade() {
                if app.get_show_import_dialog() && !app.get_import_busy() {
                    app.set_show_import_dialog(false);
                    return EventResult::PreventDefault;
                }
            }
        }

        if matches!(
            event,
            WindowEvent::Resized(_)
                | WindowEvent::ScaleFactorChanged { .. }
                | WindowEvent::Moved(_)
        ) {
            if let Some(app) = weak.upgrade() {
                sync_video_embed(&app, &controller_for_window);
            }
        }
        EventResult::Propagate
    });

    let settings_weak = settings.as_weak();
    settings.on_close_requested(move || {
        if let Some(settings) = settings_weak.upgrade() {
            let _ = settings.hide();
        }
    });

    let settings_weak = settings.as_weak();
    settings.window().on_winit_window_event(move |_, event| {
        if is_escape_key_press(event) {
            if let Some(settings) = settings_weak.upgrade() {
                let _ = settings.hide();
            }
            return EventResult::PreventDefault;
        }
        EventResult::Propagate
    });

    settings
        .window()
        .on_close_requested(|| CloseRequestResponse::HideWindow);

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

    let settings_weak = settings.as_weak();
    settings.on_copy_settings_value(move |value| {
        if let Some(settings) = settings_weak.upgrade() {
            copy_settings_value(&settings, value.to_string());
        }
    });

    let settings_weak = settings.as_weak();
    settings.on_reveal_settings_path(move |path| {
        reveal_settings_path(settings_weak.clone(), path.to_string());
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    settings.on_refresh_app_status(move || {
        refresh_app_status(app_weak.clone(), settings_weak.clone());
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    settings.on_setup_dependency_tool(move |tool| {
        setup_dependency_tool(app_weak.clone(), settings_weak.clone(), tool.to_string());
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    settings.on_refresh_local_llm_status(move || {
        refresh_local_llm_status(app_weak.clone(), settings_weak.clone());
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    settings.on_setup_local_ai(move || {
        setup_local_ai(app_weak.clone(), settings_weak.clone());
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    settings.on_select_local_llm_model(move |model| {
        select_local_llm_model(app_weak.clone(), settings_weak.clone(), model.to_string());
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    let state_for_semantic = state.clone();
    settings.on_setup_semantic_index(move || {
        run_semantic_index_action(
            app_weak.clone(),
            settings_weak.clone(),
            state_for_semantic.clone(),
        );
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    let state_for_local_semantic = state.clone();
    settings.on_add_local_semantic_model(move || {
        add_local_semantic_model(
            app_weak.clone(),
            settings_weak.clone(),
            state_for_local_semantic.clone(),
        );
    });

    let app_weak = app.as_weak();
    let settings_weak = settings.as_weak();
    settings.on_export_local_llm_training(move || {
        export_local_llm_training_data(app_weak.clone(), settings_weak.clone());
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
                false,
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
                true,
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
                true,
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
    let settings_weak = settings.as_weak();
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
                limit: import_limit_from_ui(app.get_import_limit_enabled(), app.get_import_limit()),
                transcribe: Some(app.get_import_transcribe()),
                whisper_model: non_empty(app.get_whisper_model().to_string()),
                whisper_command: Some("whisper-cli".to_string()),
                ffmpeg_command: Some("ffmpeg".to_string()),
            };
            run_import(
                weak.clone(),
                settings_weak.clone(),
                state_for_import.clone(),
                request,
            );
        }
    });

    let weak = app.as_weak();
    let state_for_cancel_import = state.clone();
    app.on_cancel_import(move || {
        request_cancel_import(weak.clone(), state_for_cancel_import.clone());
    });

    let weak = app.as_weak();
    let state_for_refresh = state.clone();
    app.on_refresh_library(move || {
        load_library(weak.clone(), state_for_refresh.clone());
    });

    let weak = app.as_weak();
    let state_for_result = state.clone();
    let controller_for_result = video_controller.clone();
    app.on_select_result(
        move |index,
              segment_id,
              media_id,
              start_ms,
              end_ms,
              title,
              timestamp,
              open_timestamp,
              url,
              chapter_title,
              chapter_timestamp,
              chapter_url,
              snippet,
              embed_url| {
            if let Some(app) = weak.upgrade() {
                app.set_selected_segment_id(segment_id);
                app.set_selected_media_id(media_id);
                app.set_selected_title(title);
                app.set_selected_timestamp(timestamp);
                app.set_selected_open_timestamp(open_timestamp);
                app.set_selected_url(url);
                app.set_selected_chapter_title(chapter_title);
                app.set_selected_chapter_timestamp(chapter_timestamp);
                app.set_selected_chapter_url(chapter_url);
                app.set_selected_snippet(snippet);
                app.set_expanded_result_index(index);
                app.set_expanded_answer_detail_row_index(-1);
                app.set_expanded_answer_detail_segment_id(0);
                app.set_active_embed_url(embed_url);
                load_transcript_context(
                    weak.clone(),
                    state_for_result.clone(),
                    media_id as i64,
                    TimeMs(i64::from(start_ms)),
                    TimeMs(i64::from(end_ms)),
                );
                load_clip_context(
                    weak.clone(),
                    state_for_result.clone(),
                    backend::ClipContextRequest {
                        query: app.get_search_query().to_string(),
                        segment_id: i64::from(segment_id),
                        media_id: i64::from(media_id),
                        start_ms: i64::from(start_ms),
                        end_ms: i64::from(end_ms),
                        title: app.get_selected_title().to_string(),
                        timestamp: app.get_selected_timestamp().to_string(),
                        snippet: app.get_selected_snippet().to_string(),
                    },
                );
                sync_video_embed_deferred(&app, controller_for_result.clone());
            }
        },
    );

    let weak = app.as_weak();
    let state_for_media = state.clone();
    let controller_for_media = video_controller.clone();
    app.on_select_media(move |media_id, title| {
        if let Some(app) = weak.upgrade() {
            app.set_selected_segment_id(0);
            app.set_selected_media_id(media_id);
            app.set_selected_title(title);
            app.set_selected_timestamp(SharedString::new());
            app.set_selected_open_timestamp(SharedString::new());
            app.set_selected_url(SharedString::new());
            app.set_selected_chapter_title(SharedString::new());
            app.set_selected_chapter_timestamp(SharedString::new());
            app.set_selected_chapter_url(SharedString::new());
            app.set_selected_snippet(SharedString::new());
            app.set_expanded_result_index(-1);
            app.set_active_embed_url(SharedString::new());
            sync_video_embed_deferred(&app, controller_for_media.clone());
            load_transcript(weak.clone(), state_for_media.clone(), media_id as i64);
        }
    });

    let weak = app.as_weak();
    app.on_open_selected(move || {
        if let Some(app) = weak.upgrade() {
            let media_id = app.get_selected_media_id();
            let segment_id = app.get_selected_segment_id();
            let timestamp = app.get_selected_open_timestamp();
            if media_id > 0 && !timestamp.is_empty() {
                record_search_feedback_best_effort(
                    app.get_search_query().to_string(),
                    Some(i64::from(segment_id)),
                    i64::from(media_id),
                    "opened",
                );
                run_open_media_at(weak.clone(), media_id as i64, timestamp.to_string());
            }
        }
    });

    let weak = app.as_weak();
    app.on_open_selected_chapter(move || {
        if let Some(app) = weak.upgrade() {
            let media_id = app.get_selected_media_id();
            let segment_id = app.get_selected_segment_id();
            let timestamp = app.get_selected_chapter_timestamp();
            if media_id > 0 && !timestamp.is_empty() {
                record_search_feedback_best_effort(
                    app.get_search_query().to_string(),
                    Some(i64::from(segment_id)),
                    i64::from(media_id),
                    "opened",
                );
                run_open_media_at(weak.clone(), media_id as i64, timestamp.to_string());
            }
        }
    });

    let weak = app.as_weak();
    app.on_copy_selected_url(move || {
        if let Some(app) = weak.upgrade() {
            copy_selected_url(&app);
        }
    });

    let weak = app.as_weak();
    let controller_for_detail = video_controller.clone();
    app.on_toggle_answer_detail_row(
        move |row_index,
              segment_id,
              media_id,
              start_ms,
              end_ms,
              title,
              timestamp,
              open_url,
              embed_url| {
            if let Some(app) = weak.upgrade() {
                if app.get_expanded_answer_detail_row_index() == row_index {
                    app.set_expanded_answer_detail_row_index(-1);
                    app.set_expanded_answer_detail_segment_id(0);
                    app.set_active_embed_url(SharedString::new());
                    reset_video_host_geometry(&app);
                    sync_video_embed_deferred(&app, controller_for_detail.clone());
                    return;
                }

                app.set_result_tab_index(0);
                app.set_expanded_answer_detail_row_index(row_index);
                app.set_expanded_answer_detail_segment_id(segment_id);
                app.set_expanded_result_index(-1);
                app.set_selected_segment_id(segment_id);
                app.set_selected_media_id(media_id);
                app.set_selected_title(title);
                app.set_selected_timestamp(timestamp.clone());
                app.set_selected_open_timestamp(timestamp);
                app.set_selected_url(open_url);
                app.set_selected_chapter_title(SharedString::new());
                app.set_selected_chapter_timestamp(SharedString::new());
                app.set_selected_chapter_url(SharedString::new());
                app.set_selected_snippet(SharedString::new());
                app.set_active_embed_url(embed_url);
                reset_video_host_geometry(&app);
                let _ = (start_ms, end_ms);
                sync_video_embed_deferred(&app, controller_for_detail.clone());
            }
        },
    );

    let weak = app.as_weak();
    let state_for_citation = state.clone();
    app.on_open_library_answer_citation(move |index| {
        if index < 0 {
            return;
        }
        let citation = {
            let citations = state_for_citation.library_answer_citations.lock().unwrap();
            citations.get(index as usize).cloned()
        };
        let Some(citation) = citation else {
            return;
        };
        let open_context_seconds = if let Some(app) = weak.upgrade() {
            record_search_feedback_best_effort(
                app.get_search_query().to_string(),
                Some(citation.segment_id),
                citation.media_id,
                "opened_answer_citation",
            );
            app.get_open_context_seconds()
        } else {
            3
        };
        run_open_media_at(
            weak.clone(),
            citation.media_id,
            citation_open_timestamp(&citation, open_context_seconds).format_display(),
        );
    });

    let weak = app.as_weak();
    let state_for_citation = state.clone();
    app.on_copy_library_answer_citation_url(move |index| {
        if index < 0 {
            return;
        }
        let citation = {
            let citations = state_for_citation.library_answer_citations.lock().unwrap();
            citations.get(index as usize).cloned()
        };
        let Some(citation) = citation else {
            return;
        };
        if let Some(app) = weak.upgrade() {
            copy_library_answer_citation_url(&app, citation);
        }
    });

    let weak = app.as_weak();
    app.on_open_media(move |media_id| {
        if media_id > 0 {
            if let Some(app) = weak.upgrade() {
                record_search_feedback_best_effort(
                    app.get_search_query().to_string(),
                    None,
                    i64::from(media_id),
                    "opened",
                );
            }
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
                ExportJob {
                    media_id: media_id as i64,
                    format: format.to_string(),
                    cleanup_enabled: app.get_cleanup_enabled(),
                    cleanup_command: app.get_cleanup_command().to_string(),
                    cleanup_args: app.get_cleanup_args().to_string(),
                    cleanup_model: app.get_cleanup_model().to_string(),
                    path,
                },
            );
        }
    });
}

fn apply_status_to_app(
    app: &AppWindow,
    status: &backend::AppStatus,
    semantic: &backend::SemanticStatusResponse,
    speaker_diagnostics: &fim_core::SpeakerDiagnostics,
    local_llm: &backend::LocalLlmStatusResponse,
) {
    app.set_data_dir(status.data_dir.clone().into());
    app.set_database_path(status.db_path.clone().into());
    app.set_diagnostic_log_dir(status.log_dir.clone().into());
    app.set_ytdlp_available(status.ytdlp_available);
    app.set_ytdlp_status(
        tool_summary(status.ytdlp_available, status.ytdlp_version.as_deref()).into(),
    );
    app.set_ffmpeg_available(status.ffmpeg_available);
    app.set_ffmpeg_status(
        tool_summary(status.ffmpeg_available, status.ffmpeg_version.as_deref()).into(),
    );
    apply_semantic_status_to_app(app, semantic);
    apply_speaker_diagnostics_to_app(app, speaker_diagnostics);
    apply_local_llm_status_to_app(app, local_llm);
}

fn apply_desktop_settings_to_app(app: &AppWindow, settings: &backend::DesktopSettings) {
    app.set_semantic_setup_suggestion_dismissed(settings.semantic_setup_suggestion_dismissed);
}

fn apply_semantic_status_to_app(app: &AppWindow, status: &backend::SemanticStatusResponse) {
    app.set_semantic_status(semantic_summary(status).into());
    let (badge, tone) = semantic_status_badge(status);
    app.set_semantic_status_badge(badge.into());
    app.set_semantic_status_tone(tone);
    app.set_semantic_action_label(semantic_action_label(status).into());

    let options = status
        .profiles
        .iter()
        .map(|profile| SharedString::from(profile.profile_key.clone()))
        .collect::<Vec<_>>();
    let current_profile = app.get_semantic_profile().to_string();
    let selected_profile = if options
        .iter()
        .any(|profile| profile.as_str() == current_profile)
    {
        current_profile
    } else {
        status
            .profiles
            .iter()
            .find(|profile| profile.is_default)
            .or_else(|| status.profiles.first())
            .map(|profile| profile.profile_key.clone())
            .unwrap_or_default()
    };
    let selected_index = options
        .iter()
        .position(|profile| profile.as_str() == selected_profile)
        .map(|index| index as i32)
        .unwrap_or(-1);
    app.set_semantic_profile(selected_profile.into());
    app.set_semantic_profile_index(selected_index);
    app.set_semantic_profile_options(model(options));
    update_semantic_setup_suggestion(app, status);
}

fn apply_speaker_diagnostics_to_app(app: &AppWindow, status: &fim_core::SpeakerDiagnostics) {
    app.set_speaker_source_status(speaker_source_summary(status).into());
    let (badge, tone) = speaker_source_status_badge(status);
    app.set_speaker_source_status_badge(badge.into());
    app.set_speaker_source_status_tone(tone);
}

fn update_semantic_setup_suggestion(app: &AppWindow, status: &backend::SemanticStatusResponse) {
    let settings = backend::DesktopSettings {
        semantic_setup_suggestion_dismissed: app.get_semantic_setup_suggestion_dismissed(),
    };
    app.set_semantic_setup_suggestion_visible(backend::semantic_setup_suggestion_visible(
        status,
        &settings,
        app.get_semantic_busy(),
    ));
}

fn apply_local_llm_status_to_app(app: &AppWindow, status: &backend::LocalLlmStatusResponse) {
    app.set_local_llm_status(local_llm_summary(status).into());
    app.set_local_llm_provider(status.provider.clone().into());
    let selected_model = status
        .model_key
        .clone()
        .unwrap_or_else(|| "None".to_string());
    app.set_local_llm_model(selected_model.clone().into());
    let model_options = status
        .model_options
        .iter()
        .map(|model| SharedString::from(model.clone()))
        .collect::<Vec<_>>();
    let selected_index = model_options
        .iter()
        .position(|model| model.as_str().eq_ignore_ascii_case(&selected_model))
        .map(|index| index as i32)
        .unwrap_or(-1);
    app.set_local_llm_model_options(model(model_options));
    app.set_local_llm_model_index(selected_index);
    app.set_local_llm_running(status.running);
    app.set_local_llm_model_installed(status.model_installed);
    app.set_local_llm_ready(status.ready);
    let (badge, tone) = local_llm_status_badge(status);
    app.set_local_llm_status_badge(badge.into());
    app.set_local_llm_status_tone(tone);
}

fn copy_settings_value(settings: &SettingsWindow, value: String) {
    if value.trim().is_empty() {
        return;
    }
    match ClipboardContext::new().and_then(|mut clipboard| clipboard.set_contents(value.clone())) {
        Ok(()) => {
            diagnostics::info(
                "settings",
                "settings.valueCopied",
                diagnostics::fields([("valueLength", LogField::public_usize(value.len()))]),
            );
            settings.set_settings_message("Copied to clipboard".into());
            settings.set_settings_message_is_error(false);
        }
        Err(error) => {
            diagnostics::warning(
                "settings",
                "settings.valueCopyFailed",
                diagnostics::fields([("error", LogField::error(error.to_string()))]),
            );
            settings.set_settings_message(format!("Copy failed: {error}").into());
            settings.set_settings_message_is_error(true);
        }
    }
}

fn reveal_settings_path(settings_weak: Weak<SettingsWindow>, path: String) {
    if let Some(settings) = settings_weak.upgrade() {
        settings.set_settings_message("Opening in file browser".into());
        settings.set_settings_message_is_error(false);
    }

    thread::spawn(move || {
        diagnostics::info(
            "settings",
            "settings.pathRevealRequested",
            diagnostics::fields([("path", LogField::path(path.clone()))]),
        );
        let result = backend::reveal_path(&path);
        let _ = settings_weak.upgrade_in_event_loop(move |settings| match result {
            Ok(()) => {
                diagnostics::info(
                    "settings",
                    "settings.pathRevealFinished",
                    diagnostics::fields([("path", LogField::path(path.clone()))]),
                );
                settings.set_settings_message("Opened in file browser".into());
                settings.set_settings_message_is_error(false);
            }
            Err(error) => {
                diagnostics::warning(
                    "settings",
                    "settings.pathRevealFailed",
                    diagnostics::fields([
                        ("path", LogField::path(path.clone())),
                        ("error", LogField::error(format!("{error:#}"))),
                    ]),
                );
                settings.set_settings_message(format!("Reveal failed: {error:#}").into());
                settings.set_settings_message_is_error(true);
            }
        });
    });
}

fn refresh_app_status(weak: Weak<AppWindow>, settings_weak: Weak<SettingsWindow>) {
    diagnostics::info(
        "settings",
        "settings.statusRefreshStarted",
        diagnostics::no_fields(),
    );
    if let Some(app) = weak.upgrade() {
        app.set_status_message("Refreshing app status".into());
    }
    if let Some(settings) = settings_weak.upgrade() {
        settings.set_app_status_busy(true);
        settings.set_settings_message("Refreshing status".into());
        settings.set_settings_message_is_error(false);
    }

    thread::spawn(move || {
        let status = backend::app_status();
        let semantic = backend::semantic_status();
        let speaker_diagnostics = backend::speaker_diagnostics();
        let local_llm = backend::local_llm_status();
        let desktop_settings = backend::desktop_settings();

        let _ = weak.upgrade_in_event_loop(move |app| {
            if let Some(settings) = settings_weak.upgrade() {
                settings.set_app_status_busy(false);
            }
            match (
                status,
                semantic,
                speaker_diagnostics,
                local_llm,
                desktop_settings,
            ) {
                (
                    Ok(status),
                    Ok(semantic),
                    Ok(speaker_diagnostics),
                    Ok(local_llm),
                    Ok(desktop_settings),
                ) => {
                    diagnostics::info(
                        "settings",
                        "settings.statusRefreshFinished",
                        diagnostics::fields([
                            ("dataDir", LogField::path(status.data_dir.clone())),
                            ("logDir", LogField::path(status.log_dir.clone())),
                            (
                                "semanticProfiles",
                                LogField::public_usize(semantic.profile_count),
                            ),
                            (
                                "speakerTurns",
                                LogField::public_i64(speaker_diagnostics.speaker_turn_count),
                            ),
                            ("localAiReady", LogField::public_bool(local_llm.ready)),
                        ]),
                    );
                    apply_desktop_settings_to_app(&app, &desktop_settings);
                    apply_status_to_app(&app, &status, &semantic, &speaker_diagnostics, &local_llm);
                    app.set_error_message(SharedString::new());
                    app.set_status_message(SharedString::new());
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                        settings.set_settings_message("Status refreshed".into());
                        settings.set_settings_message_is_error(false);
                    }
                }
                (status, semantic, speaker_diagnostics, local_llm, desktop_settings) => {
                    let message = status
                        .err()
                        .or_else(|| semantic.err())
                        .or_else(|| speaker_diagnostics.err())
                        .or_else(|| local_llm.err())
                        .or_else(|| desktop_settings.err())
                        .map(|error| format!("{error:#}"))
                        .unwrap_or_else(|| "failed to refresh app status".to_string());
                    diagnostics::warning(
                        "settings",
                        "settings.statusRefreshFailed",
                        diagnostics::fields([("error", LogField::error(message.clone()))]),
                    );
                    app.set_error_message(message.clone().into());
                    app.set_status_message(SharedString::new());
                    if let Some(settings) = settings_weak.upgrade() {
                        settings.set_settings_message(message.into());
                        settings.set_settings_message_is_error(true);
                    }
                }
            }
        });
    });
}

fn setup_dependency_tool(weak: Weak<AppWindow>, settings_weak: Weak<SettingsWindow>, tool: String) {
    diagnostics::info(
        "settings",
        "settings.dependencySetupStarted",
        diagnostics::fields([("tool", LogField::public_string(tool.clone()))]),
    );
    if let Some(app) = weak.upgrade() {
        app.set_status_message(format!("Installing {tool}").into());
    }
    if let Some(settings) = settings_weak.upgrade() {
        settings.set_app_status_busy(true);
        settings.set_settings_message(format!("Installing {tool}").into());
        settings.set_settings_message_is_error(false);
    }

    thread::spawn(move || {
        let result = backend::setup_dependency_tool(&tool).and_then(|status| {
            let semantic = backend::semantic_status()?;
            let speaker_diagnostics = backend::speaker_diagnostics()?;
            let local_llm = backend::local_llm_status()?;
            Ok((status, semantic, speaker_diagnostics, local_llm))
        });
        let _ = weak.upgrade_in_event_loop(move |app| {
            if let Some(settings) = settings_weak.upgrade() {
                settings.set_app_status_busy(false);
            }
            match result {
                Ok((status, semantic, speaker_diagnostics, local_llm)) => {
                    diagnostics::info(
                        "settings",
                        "settings.dependencySetupFinished",
                        diagnostics::fields([("tool", LogField::public_string(tool.clone()))]),
                    );
                    apply_status_to_app(&app, &status, &semantic, &speaker_diagnostics, &local_llm);
                    app.set_status_message(SharedString::new());
                    app.set_error_message(SharedString::new());
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                        settings.set_settings_message(format!("{tool} is ready").into());
                        settings.set_settings_message_is_error(false);
                    }
                }
                Err(error) => {
                    let message = format!("{tool} setup failed: {error:#}");
                    diagnostics::warning(
                        "settings",
                        "settings.dependencySetupFailed",
                        diagnostics::fields([
                            ("tool", LogField::public_string(tool.clone())),
                            ("error", LogField::error(format!("{error:#}"))),
                        ]),
                    );
                    app.set_status_message(message.clone().into());
                    app.set_error_message(message.clone().into());
                    if let Some(settings) = settings_weak.upgrade() {
                        settings.set_settings_message(message.into());
                        settings.set_settings_message_is_error(true);
                    }
                }
            }
        });
    });
}

fn load_initial(weak: Weak<AppWindow>, settings_weak: Weak<SettingsWindow>, state: Arc<AppState>) {
    diagnostics::info("app", "app.initialLoadStarted", diagnostics::no_fields());
    if let Some(app) = weak.upgrade() {
        app.set_library_busy(true);
        app.set_status_message("Loading library".into());
    }

    thread::spawn(move || {
        let status = backend::app_status();
        let semantic = backend::semantic_status();
        let speaker_diagnostics = backend::speaker_diagnostics();
        let local_llm = backend::local_llm_status();
        let library = backend::list_library();
        let desktop_settings = backend::desktop_settings();

        match (
            status,
            semantic,
            speaker_diagnostics,
            local_llm,
            library,
            desktop_settings,
        ) {
            (
                Ok(status),
                Ok(semantic),
                Ok(speaker_diagnostics),
                Ok(local_llm),
                Ok(library),
                Ok(desktop_settings),
            ) => {
                let update = library_update(&library.media, &library.collections);
                let auto_refresh_semantic =
                    backend::semantic_auto_refresh_needed(&semantic, library.media.len());
                diagnostics::info(
                    "app",
                    "app.initialLoadFinished",
                    diagnostics::fields([
                        ("mediaCount", LogField::public_usize(library.media.len())),
                        (
                            "collectionCount",
                            LogField::public_usize(library.collections.len()),
                        ),
                        (
                            "semanticProfiles",
                            LogField::public_usize(semantic.profile_count),
                        ),
                        (
                            "speakerTurns",
                            LogField::public_i64(speaker_diagnostics.speaker_turn_count),
                        ),
                        ("localAiReady", LogField::public_bool(local_llm.ready)),
                    ]),
                );
                {
                    let mut scopes = state.scope_collection_ids.lock().expect("scope lock");
                    *scopes = update.scope_ids.clone();
                }

                let refresh_weak = weak.clone();
                let refresh_settings_weak = settings_weak.clone();
                let refresh_state = state.clone();
                let _ = weak.upgrade_in_event_loop(move |app| {
                    apply_desktop_settings_to_app(&app, &desktop_settings);
                    apply_status_to_app(&app, &status, &semantic, &speaker_diagnostics, &local_llm);
                    apply_library_update(&app, update);
                    app.set_error_message(SharedString::new());
                    app.set_status_message(SharedString::new());
                    app.set_library_busy(false);
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                    }
                    if auto_refresh_semantic {
                        start_semantic_refresh_task(
                            refresh_weak,
                            refresh_settings_weak,
                            refresh_state,
                            SemanticRefreshTrigger::Startup,
                        );
                    }
                });
            }
            (status, semantic, speaker_diagnostics, local_llm, library, desktop_settings) => {
                let message = status
                    .err()
                    .or_else(|| semantic.err())
                    .or_else(|| speaker_diagnostics.err())
                    .or_else(|| local_llm.err())
                    .or_else(|| library.err())
                    .or_else(|| desktop_settings.err())
                    .map(|error| format!("{error:#}"))
                    .unwrap_or_else(|| "failed to load app state".to_string());
                diagnostics::error(
                    "app",
                    "app.initialLoadFailed",
                    diagnostics::fields([("error", LogField::error(message.clone()))]),
                );
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_error_message(message.into());
                    app.set_status_message(SharedString::new());
                    app.set_library_busy(false);
                });
            }
        }
    });
}

fn refresh_local_llm_status(weak: Weak<AppWindow>, settings_weak: Weak<SettingsWindow>) {
    diagnostics::info(
        "localAi",
        "localAi.statusRefreshStarted",
        diagnostics::no_fields(),
    );
    if let Some(app) = weak.upgrade() {
        app.set_local_llm_busy(true);
        app.set_status_message("Checking local AI".into());
        if let Some(settings) = settings_weak.upgrade() {
            settings.set_local_llm_busy(true);
        }
    }

    thread::spawn(move || {
        let response = backend::local_llm_status();
        let _ = weak.upgrade_in_event_loop(move |app| {
            app.set_local_llm_busy(false);
            if let Some(settings) = settings_weak.upgrade() {
                settings.set_local_llm_busy(false);
            }
            match response {
                Ok(status) => {
                    diagnostics::info(
                        "localAi",
                        "localAi.statusRefreshFinished",
                        diagnostics::fields([
                            ("provider", LogField::public_string(status.provider.clone())),
                            ("ready", LogField::public_bool(status.ready)),
                            ("running", LogField::public_bool(status.running)),
                            (
                                "modelInstalled",
                                LogField::public_bool(status.model_installed),
                            ),
                            (
                                "diagnostic",
                                LogField::error(status.diagnostic.clone().unwrap_or_default()),
                            ),
                        ]),
                    );
                    apply_local_llm_status_to_app(&app, &status);
                    app.set_status_message(SharedString::new());
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                        settings.set_settings_message("Local AI status refreshed".into());
                        settings.set_settings_message_is_error(false);
                    }
                }
                Err(error) => {
                    let message = format!("Local AI status failed: {error:#}");
                    diagnostics::warning(
                        "localAi",
                        "localAi.statusRefreshFailed",
                        diagnostics::fields([("error", LogField::error(format!("{error:#}")))]),
                    );
                    app.set_status_message(message.clone().into());
                    app.set_error_message(message.into());
                    if let Some(settings) = settings_weak.upgrade() {
                        settings.set_settings_message("Local AI status failed".into());
                        settings.set_settings_message_is_error(true);
                    }
                }
            }
        });
    });
}

fn setup_local_ai(weak: Weak<AppWindow>, settings_weak: Weak<SettingsWindow>) {
    diagnostics::info("localAi", "localAi.setupStarted", diagnostics::no_fields());
    if let Some(app) = weak.upgrade() {
        app.set_local_llm_busy(true);
        app.set_status_message("Setting up local AI".into());
        if let Some(settings) = settings_weak.upgrade() {
            settings.set_local_llm_busy(true);
            settings.set_settings_message("Setting up local AI".into());
            settings.set_settings_message_is_error(false);
        }
    }

    thread::spawn(move || {
        let response = backend::setup_local_ai();
        let _ = weak.upgrade_in_event_loop(move |app| {
            app.set_local_llm_busy(false);
            if let Some(settings) = settings_weak.upgrade() {
                settings.set_local_llm_busy(false);
            }
            match response {
                Ok(status) => {
                    diagnostics::info(
                        "localAi",
                        "localAi.setupFinished",
                        diagnostics::fields([
                            ("provider", LogField::public_string(status.provider.clone())),
                            ("ready", LogField::public_bool(status.ready)),
                            ("running", LogField::public_bool(status.running)),
                            (
                                "modelInstalled",
                                LogField::public_bool(status.model_installed),
                            ),
                            (
                                "diagnostic",
                                LogField::error(status.diagnostic.clone().unwrap_or_default()),
                            ),
                        ]),
                    );
                    let ready = status.ready;
                    apply_local_llm_status_to_app(&app, &status);
                    app.set_status_message(SharedString::new());
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                        settings.set_settings_message(
                            if ready {
                                "Local AI is ready"
                            } else {
                                "Local AI setup needs attention"
                            }
                            .into(),
                        );
                        settings.set_settings_message_is_error(!ready);
                    }
                }
                Err(error) => {
                    let message = format!("Local AI setup failed: {error:#}");
                    diagnostics::warning(
                        "localAi",
                        "localAi.setupFailed",
                        diagnostics::fields([("error", LogField::error(format!("{error:#}")))]),
                    );
                    app.set_status_message(message.clone().into());
                    app.set_error_message(message.into());
                    if let Some(settings) = settings_weak.upgrade() {
                        settings.set_settings_message("Local AI setup failed".into());
                        settings.set_settings_message_is_error(true);
                    }
                }
            }
        });
    });
}

fn select_local_llm_model(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    model: String,
) {
    let model = model.trim().to_string();
    if model.is_empty() {
        return;
    }
    diagnostics::info(
        "localAi",
        "localAi.modelSelectionStarted",
        diagnostics::fields([("model", LogField::public_string(model.clone()))]),
    );
    if let Some(app) = weak.upgrade() {
        app.set_local_llm_busy(true);
        app.set_status_message(format!("Selecting response model {model}").into());
        if let Some(settings) = settings_weak.upgrade() {
            settings.set_local_llm_busy(true);
            settings.set_settings_message(format!("Selecting {model}").into());
            settings.set_settings_message_is_error(false);
        }
    }

    thread::spawn(move || {
        let response = backend::set_local_llm_model(&model);
        let _ = weak.upgrade_in_event_loop(move |app| {
            app.set_local_llm_busy(false);
            if let Some(settings) = settings_weak.upgrade() {
                settings.set_local_llm_busy(false);
            }
            match response {
                Ok(status) => {
                    diagnostics::info(
                        "localAi",
                        "localAi.modelSelectionFinished",
                        diagnostics::fields([
                            ("model", LogField::public_string(model.clone())),
                            ("ready", LogField::public_bool(status.ready)),
                            (
                                "modelInstalled",
                                LogField::public_bool(status.model_installed),
                            ),
                        ]),
                    );
                    let ready = status.ready;
                    apply_local_llm_status_to_app(&app, &status);
                    app.set_status_message(
                        if ready {
                            format!("Response model selected: {model}")
                        } else {
                            format!("Response model selected: {model}; install it to use Local AI")
                        }
                        .into(),
                    );
                    app.set_error_message(SharedString::new());
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                        settings.set_settings_message(
                            if ready {
                                format!("Response model selected: {model}")
                            } else {
                                format!("{model} needs installation")
                            }
                            .into(),
                        );
                        settings.set_settings_message_is_error(false);
                    }
                }
                Err(error) => {
                    let message = format!("Response model selection failed: {error:#}");
                    diagnostics::warning(
                        "localAi",
                        "localAi.modelSelectionFailed",
                        diagnostics::fields([
                            ("model", LogField::public_string(model.clone())),
                            ("error", LogField::error(format!("{error:#}"))),
                        ]),
                    );
                    app.set_status_message(message.clone().into());
                    app.set_error_message(message.clone().into());
                    if let Some(settings) = settings_weak.upgrade() {
                        settings.set_settings_message(message.into());
                        settings.set_settings_message_is_error(true);
                    }
                }
            }
        });
    });
}

fn setup_semantic_index(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    state: Arc<AppState>,
) {
    run_semantic_setup_task(
        weak,
        settings_weak,
        state,
        "semantic.setupStarted",
        "Setting up semantic indexing",
        backend::setup_semantic_index_with_progress,
    );
}

fn run_semantic_index_action(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    state: Arc<AppState>,
) {
    let action = weak
        .upgrade()
        .map(|app| app.get_semantic_action_label().to_string())
        .unwrap_or_default();
    if action == "Install" || action.is_empty() {
        setup_semantic_index(weak, settings_weak, state);
    } else {
        start_semantic_refresh_task(weak, settings_weak, state, SemanticRefreshTrigger::Manual);
    }
}

fn dismiss_semantic_setup_suggestion(weak: Weak<AppWindow>) {
    if let Some(app) = weak.upgrade() {
        app.set_semantic_setup_suggestion_dismissed(true);
        app.set_semantic_setup_suggestion_visible(false);
        app.set_status_message("Semantic setup hidden".into());
        app.set_error_message(SharedString::new());
    }
    diagnostics::info(
        "semantic",
        "semantic.setupSuggestionDismissed",
        diagnostics::no_fields(),
    );
    thread::spawn(move || {
        let result = backend::dismiss_semantic_setup_suggestion();
        let _ = weak.upgrade_in_event_loop(move |app| {
            if let Err(error) = result {
                diagnostics::warning(
                    "semantic",
                    "semantic.setupSuggestionDismissFailed",
                    diagnostics::fields([("error", LogField::error(format!("{error:#}")))]),
                );
                app.set_semantic_setup_suggestion_dismissed(false);
                let message = format!("Could not save semantic setup preference: {error:#}");
                app.set_error_message(message.into());
                if let Ok(status) = backend::semantic_status() {
                    apply_semantic_status_to_app(&app, &status);
                }
            }
        });
    });
}

fn add_local_semantic_model(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    state: Arc<AppState>,
) {
    let Some(path) = rfd::FileDialog::new()
        .add_filter("ONNX model", &["onnx"])
        .pick_file()
    else {
        return;
    };
    let path = path.to_string_lossy().to_string();
    run_semantic_setup_task(
        weak,
        settings_weak,
        state,
        "semantic.localModelImportStarted",
        "Adding local semantic model",
        move |progress| backend::import_local_semantic_model_with_progress(&path, progress),
    );
}

fn refresh_semantic_index_after_import(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    state: Arc<AppState>,
) {
    start_semantic_refresh_task(weak, settings_weak, state, SemanticRefreshTrigger::Import);
}

fn start_semantic_refresh_task(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    state: Arc<AppState>,
    trigger: SemanticRefreshTrigger,
) {
    let generation = state.semantic_generation.fetch_add(1, Ordering::SeqCst) + 1;
    diagnostics::info(
        "semantic",
        trigger.started_event(),
        diagnostics::fields([("generation", LogField::public_u64(generation))]),
    );
    if let Some(app) = weak.upgrade() {
        app.set_semantic_busy(true);
        app.set_semantic_progress_visible(true);
        app.set_semantic_progress_label(trigger.working_message().into());
        app.set_semantic_progress_fraction(0.0);
        app.set_status_message(trigger.working_message().into());
        if let Some(settings) = settings_weak.upgrade() {
            settings.set_semantic_busy(true);
            settings.set_semantic_progress_visible(true);
            settings.set_semantic_progress_label(trigger.working_message().into());
            settings.set_semantic_progress_fraction(0.0);
            settings.set_settings_message(trigger.working_message().into());
            settings.set_settings_message_is_error(false);
        }
    }

    let progress_weak = weak.clone();
    let progress_settings_weak = settings_weak.clone();
    let progress_state = state.clone();
    thread::spawn(move || {
        let mut progress = move |update| {
            publish_semantic_progress(
                progress_weak.clone(),
                progress_settings_weak.clone(),
                progress_state.clone(),
                generation,
                update,
            );
        };
        let result = backend::refresh_semantic_index_if_configured_with_progress(&mut progress)
            .and_then(|summary| backend::semantic_status().map(|status| (summary, status)));
        if state.semantic_generation.load(Ordering::SeqCst) != generation {
            diagnostics::diagnostic(
                "semantic",
                "semantic.staleResultDiscarded",
                diagnostics::fields([("generation", LogField::public_u64(generation))]),
            );
            return;
        }
        let _ = weak.upgrade_in_event_loop(move |app| {
            app.set_semantic_busy(false);
            clear_semantic_progress(&app);
            if let Some(settings) = settings_weak.upgrade() {
                settings.set_semantic_busy(false);
                clear_settings_semantic_progress(&settings);
            }
            match result {
                Ok((summary, status)) => {
                    apply_semantic_status_to_app(&app, &status);
                    match summary {
                        Some(summary) => {
                            diagnostics::info(
                                "semantic",
                                trigger.finished_event(),
                                diagnostics::fields([
                                    ("generation", LogField::public_u64(generation)),
                                    (
                                        "profile",
                                        LogField::public_string(summary.profile_key.clone()),
                                    ),
                                    (
                                        "embeddingsWritten",
                                        LogField::public_usize(summary.embeddings_written),
                                    ),
                                    (
                                        "vectorsIndexed",
                                        LogField::public_usize(summary.vector_rows_indexed),
                                    ),
                                ]),
                            );
                            app.set_status_message(semantic_setup_summary(&summary).into());
                        }
                        None => {
                            diagnostics::info(
                                "semantic",
                                trigger.skipped_event(),
                                diagnostics::fields([(
                                    "generation",
                                    LogField::public_u64(generation),
                                )]),
                            );
                        }
                    }
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                    }
                }
                Err(error) => {
                    diagnostics::warning(
                        "semantic",
                        trigger.failed_event(),
                        diagnostics::fields([
                            ("generation", LogField::public_u64(generation)),
                            ("error", LogField::error(format!("{error:#}"))),
                        ]),
                    );
                    let message = format!("Semantic index refresh failed: {error:#}");
                    app.set_status_message(message.clone().into());
                    if let Some(settings) = settings_weak.upgrade() {
                        settings.set_settings_message(message.into());
                        settings.set_settings_message_is_error(true);
                    }
                }
            }
        });
    });
}

fn publish_semantic_progress(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    state: Arc<AppState>,
    generation: u64,
    update: backend::SemanticSetupProgress,
) {
    if state.semantic_generation.load(Ordering::SeqCst) != generation {
        return;
    }
    let label = semantic_progress_display_label(&update);
    let fraction = semantic_progress_fraction(&update);
    let _ = weak.upgrade_in_event_loop(move |app| {
        if state.semantic_generation.load(Ordering::SeqCst) != generation {
            return;
        }
        app.set_semantic_progress_visible(true);
        app.set_semantic_progress_label(label.clone().into());
        app.set_semantic_progress_fraction(fraction);
        app.set_status_message(label.clone().into());
        if let Some(settings) = settings_weak.upgrade() {
            settings.set_semantic_progress_visible(true);
            settings.set_semantic_progress_label(label.clone().into());
            settings.set_semantic_progress_fraction(fraction);
            settings.set_settings_message(label.into());
            settings.set_settings_message_is_error(false);
        }
    });
}

fn semantic_progress_fraction(update: &backend::SemanticSetupProgress) -> f32 {
    if update.total == 0 {
        return 0.0;
    }
    (update.completed as f32 / update.total as f32).clamp(0.0, 1.0)
}

fn semantic_progress_display_label(update: &backend::SemanticSetupProgress) -> String {
    let fraction = semantic_progress_fraction(update);
    if fraction <= 0.0 || update.label.is_empty() {
        return update.label.clone();
    }
    format!("{} ({:.0}%)", update.label, fraction * 100.0)
}

fn clear_semantic_progress(app: &AppWindow) {
    app.set_semantic_progress_visible(false);
    app.set_semantic_progress_label(SharedString::new());
    app.set_semantic_progress_fraction(0.0);
}

fn clear_settings_semantic_progress(settings: &SettingsWindow) {
    settings.set_semantic_progress_visible(false);
    settings.set_semantic_progress_label(SharedString::new());
    settings.set_semantic_progress_fraction(0.0);
}

fn run_semantic_setup_task<F>(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    state: Arc<AppState>,
    event_name: &'static str,
    working_message: &'static str,
    task: F,
) where
    F: FnOnce(
            &mut dyn FnMut(backend::SemanticSetupProgress),
        ) -> anyhow::Result<backend::SemanticSetupResponse>
        + Send
        + 'static,
{
    let generation = state.semantic_generation.fetch_add(1, Ordering::SeqCst) + 1;
    diagnostics::info(
        "semantic",
        event_name,
        diagnostics::fields([("generation", LogField::public_u64(generation))]),
    );
    if let Some(app) = weak.upgrade() {
        app.set_semantic_busy(true);
        app.set_semantic_progress_visible(true);
        app.set_semantic_progress_label(working_message.into());
        app.set_semantic_progress_fraction(0.0);
        app.set_status_message(working_message.into());
        if let Some(settings) = settings_weak.upgrade() {
            settings.set_semantic_busy(true);
            settings.set_semantic_progress_visible(true);
            settings.set_semantic_progress_label(working_message.into());
            settings.set_semantic_progress_fraction(0.0);
            settings.set_settings_message(working_message.into());
            settings.set_settings_message_is_error(false);
        }
    }

    let progress_weak = weak.clone();
    let progress_settings_weak = settings_weak.clone();
    let progress_state = state.clone();
    thread::spawn(move || {
        let mut progress = move |update| {
            publish_semantic_progress(
                progress_weak.clone(),
                progress_settings_weak.clone(),
                progress_state.clone(),
                generation,
                update,
            );
        };
        let result = task(&mut progress)
            .and_then(|summary| backend::semantic_status().map(|status| (summary, status)));
        if state.semantic_generation.load(Ordering::SeqCst) != generation {
            diagnostics::diagnostic(
                "semantic",
                "semantic.staleResultDiscarded",
                diagnostics::fields([("generation", LogField::public_u64(generation))]),
            );
            return;
        }
        let _ = weak.upgrade_in_event_loop(move |app| {
            app.set_semantic_busy(false);
            clear_semantic_progress(&app);
            if let Some(settings) = settings_weak.upgrade() {
                settings.set_semantic_busy(false);
                clear_settings_semantic_progress(&settings);
            }
            match result {
                Ok((summary, status)) => {
                    diagnostics::info(
                        "semantic",
                        "semantic.setupFinished",
                        diagnostics::fields([
                            ("generation", LogField::public_u64(generation)),
                            (
                                "profile",
                                LogField::public_string(summary.profile_key.clone()),
                            ),
                            ("model", LogField::public_string(summary.model_key.clone())),
                            (
                                "embeddingsWritten",
                                LogField::public_usize(summary.embeddings_written),
                            ),
                            (
                                "vectorsIndexed",
                                LogField::public_usize(summary.vector_rows_indexed),
                            ),
                        ]),
                    );
                    apply_semantic_status_to_app(&app, &status);
                    let message = semantic_setup_summary(&summary);
                    app.set_status_message(message.clone().into());
                    app.set_error_message(SharedString::new());
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                        settings.set_settings_message(message.into());
                        settings.set_settings_message_is_error(summary.embeddings_failed > 0);
                    }
                }
                Err(error) => {
                    let message = format!("Semantic setup failed: {error:#}");
                    diagnostics::warning(
                        "semantic",
                        "semantic.setupFailed",
                        diagnostics::fields([
                            ("generation", LogField::public_u64(generation)),
                            ("error", LogField::error(format!("{error:#}"))),
                        ]),
                    );
                    app.set_status_message(message.clone().into());
                    app.set_error_message(message.clone().into());
                    if let Some(settings) = settings_weak.upgrade() {
                        settings.set_settings_message(message.into());
                        settings.set_settings_message_is_error(true);
                    }
                }
            }
        });
    });
}

fn export_local_llm_training_data(weak: Weak<AppWindow>, settings_weak: Weak<SettingsWindow>) {
    diagnostics::info(
        "localAi",
        "localAi.trainingExportStarted",
        diagnostics::no_fields(),
    );
    if let Some(app) = weak.upgrade() {
        app.set_local_llm_busy(true);
        app.set_status_message("Exporting local AI training data".into());
        if let Some(settings) = settings_weak.upgrade() {
            settings.set_local_llm_busy(true);
        }
    }

    thread::spawn(move || {
        let response = backend::export_local_llm_training_data()
            .and_then(|export| backend::local_llm_status().map(|status| (export, status)));
        let _ = weak.upgrade_in_event_loop(move |app| {
            app.set_local_llm_busy(false);
            if let Some(settings) = settings_weak.upgrade() {
                settings.set_local_llm_busy(false);
            }
            match response {
                Ok((export, status)) => {
                    diagnostics::info(
                        "localAi",
                        "localAi.trainingExportFinished",
                        diagnostics::fields([
                            ("path", LogField::path(export.path.clone())),
                            ("mediaCount", LogField::public_usize(export.media_count)),
                            ("exampleCount", LogField::public_usize(export.example_count)),
                            (
                                "fingerprint",
                                LogField::public_string(short_hash(&export.fingerprint_sha256)),
                            ),
                        ]),
                    );
                    apply_local_llm_status_to_app(&app, &status);
                    app.set_status_message(
                        format!(
                            "Exported {} local AI training examples from {} media to {} (fingerprint {})",
                            export.example_count,
                            export.media_count,
                            export.path,
                            short_hash(&export.fingerprint_sha256)
                        )
                        .into(),
                    );
                    if let Some(settings) = settings_weak.upgrade() {
                        sync_settings_from_app(&app, &settings);
                        settings.set_settings_message("Training data exported".into());
                        settings.set_settings_message_is_error(false);
                    }
                }
                Err(error) => {
                    let message = format!("Local AI training export failed: {error:#}");
                    diagnostics::warning(
                        "localAi",
                        "localAi.trainingExportFailed",
                        diagnostics::fields([("error", LogField::error(format!("{error:#}")))]),
                    );
                    app.set_status_message(message.clone().into());
                    app.set_error_message(message.into());
                    if let Some(settings) = settings_weak.upgrade() {
                        settings.set_settings_message("Training export failed".into());
                        settings.set_settings_message_is_error(true);
                    }
                }
            }
        });
    });
}

#[cfg(debug_assertions)]
#[derive(Clone)]
struct DebugLaunchConfig {
    query: String,
    expand_first: bool,
    scroll_y: Option<f32>,
    scroll_after_y: Option<f32>,
    scroll_after_delay: Duration,
    collapse_after: Option<Duration>,
}

#[cfg(debug_assertions)]
fn schedule_debug_launch(weak: Weak<AppWindow>, state: Arc<AppState>) {
    let Some(config) = debug_launch_config() else {
        return;
    };

    slint::Timer::single_shot(Duration::from_millis(400), move || {
        let Some(app) = weak.upgrade() else {
            return;
        };

        app.set_active_view(0);
        app.set_search_query(config.query.clone().into());
        let snapshot = search_snapshot(&app, &state, config.query.clone());
        run_debug_search(weak.clone(), state.clone(), snapshot, config.clone());
    });
}

#[cfg(debug_assertions)]
fn debug_launch_config() -> Option<DebugLaunchConfig> {
    let query = non_empty(std::env::var("FINDINMEDIA_DEBUG_QUERY").unwrap_or_default())?;
    Some(DebugLaunchConfig {
        query,
        expand_first: env_flag("FINDINMEDIA_DEBUG_EXPAND_FIRST"),
        scroll_y: env_f32("FINDINMEDIA_DEBUG_SCROLL_Y"),
        scroll_after_y: env_f32("FINDINMEDIA_DEBUG_SCROLL_AFTER_Y"),
        scroll_after_delay: env_duration_ms("FINDINMEDIA_DEBUG_SCROLL_AFTER_MS")
            .unwrap_or_else(|| Duration::from_millis(800)),
        collapse_after: env_duration_ms("FINDINMEDIA_DEBUG_COLLAPSE_AFTER_MS"),
    })
}

#[cfg(debug_assertions)]
fn run_debug_search(
    weak: Weak<AppWindow>,
    state: Arc<AppState>,
    snapshot: SearchSnapshot,
    config: DebugLaunchConfig,
) {
    let generation = state.search_generation.fetch_add(1, Ordering::SeqCst) + 1;

    if let Some(app) = weak.upgrade() {
        app.set_search_busy(true);
        app.set_status_message("Debug search".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || {
        let open_context_seconds = snapshot.open_context_seconds;
        let response = backend::search(backend::SearchRequest {
            query: snapshot.query.clone(),
            mode: snapshot.mode.clone(),
            profile: snapshot.profile.clone(),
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
                let answer_limit = if results.is_empty() {
                    0
                } else {
                    results.len().min(5)
                };
                let answer_snapshot = snapshot.clone();
                let rows = result_rows(&results, open_context_seconds);
                let first = config.expand_first.then(|| rows.first().cloned()).flatten();
                let state_for_search = state.clone();
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state_for_search.search_generation.load(Ordering::SeqCst) != generation {
                        return;
                    }
                    app.set_results(model(rows));
                    app.set_result_tab_index(0);
                    app.set_search_busy(false);
                    app.set_status_message(SharedString::new());
                    app.set_error_message(SharedString::new());
                    clear_selected_result(&app);

                    if let Some(row) = first {
                        app.invoke_select_result(
                            row.index,
                            row.segment_id,
                            row.media_id,
                            row.start_ms,
                            row.end_ms,
                            row.title,
                            row.timestamp,
                            row.open_timestamp,
                            row.url,
                            row.chapter_title,
                            row.chapter_timestamp,
                            row.chapter_url,
                            row.snippet_plain,
                            row.embed_url,
                        );
                    }

                    if let Some(scroll_y) = config.scroll_y {
                        if env_flag("FINDINMEDIA_DEBUG_LOG_VIDEO") {
                            eprintln!("debug initial scroll y={scroll_y}");
                        }
                        app.set_results_viewport_y(scroll_y);
                        app.invoke_video_host_changed();
                    }

                    if let Some(scroll_after_y) = config.scroll_after_y {
                        let weak = app.as_weak();
                        slint::Timer::single_shot(config.scroll_after_delay, move || {
                            if let Some(app) = weak.upgrade() {
                                if env_flag("FINDINMEDIA_DEBUG_LOG_VIDEO") {
                                    eprintln!("debug delayed scroll y={scroll_after_y}");
                                }
                                app.set_results_viewport_y(scroll_after_y);
                                app.invoke_video_host_changed();
                            }
                        });
                    }

                    if let Some(collapse_after) = config.collapse_after {
                        let weak = app.as_weak();
                        slint::Timer::single_shot(collapse_after, move || {
                            if let Some(app) = weak.upgrade() {
                                app.invoke_collapse_result();
                            }
                        });
                    }
                });
                if answer_limit > 0 {
                    load_library_answer(
                        weak.clone(),
                        state.clone(),
                        answer_snapshot,
                        generation,
                        answer_limit,
                    );
                }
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

#[cfg(debug_assertions)]
fn env_flag(name: &str) -> bool {
    matches!(
        std::env::var(name)
            .unwrap_or_default()
            .trim()
            .to_ascii_lowercase()
            .as_str(),
        "1" | "true" | "yes" | "on"
    )
}

#[cfg(debug_assertions)]
fn env_f32(name: &str) -> Option<f32> {
    std::env::var(name).ok()?.trim().parse().ok()
}

#[cfg(debug_assertions)]
fn env_duration_ms(name: &str) -> Option<Duration> {
    let millis = std::env::var(name).ok()?.trim().parse().ok()?;
    Some(Duration::from_millis(millis))
}

fn load_library(weak: Weak<AppWindow>, state: Arc<AppState>) {
    diagnostics::info(
        "library",
        "library.refreshStarted",
        diagnostics::no_fields(),
    );
    if let Some(app) = weak.upgrade() {
        app.set_library_busy(true);
        app.set_status_message("Refreshing library".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || match backend::list_library() {
        Ok(library) => {
            diagnostics::info(
                "library",
                "library.refreshFinished",
                diagnostics::fields([
                    ("mediaCount", LogField::public_usize(library.media.len())),
                    (
                        "collectionCount",
                        LogField::public_usize(library.collections.len()),
                    ),
                ]),
            );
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
            diagnostics::warning(
                "library",
                "library.refreshFailed",
                diagnostics::fields([("error", LogField::error(format!("{error:#}")))]),
            );
            let message = format!("{error:#}");
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_error_message(message.into());
                app.set_status_message(SharedString::new());
                app.set_library_busy(false);
            });
        }
    });
}

fn run_import(
    weak: Weak<AppWindow>,
    settings_weak: Weak<SettingsWindow>,
    state: Arc<AppState>,
    request: backend::ImportRequest,
) {
    if request.input.trim().is_empty() {
        return;
    }

    let generation = state.import_generation.fetch_add(1, Ordering::SeqCst) + 1;
    diagnostics::info(
        "import",
        "import.started",
        diagnostics::fields([
            ("generation", LogField::public_u64(generation)),
            ("input", LogField::private(request.input.clone())),
            (
                "title",
                LogField::private(request.title.clone().unwrap_or_default()),
            ),
            (
                "refresh",
                LogField::public_bool(request.refresh.unwrap_or(false)),
            ),
            (
                "transcribe",
                LogField::public_bool(request.transcribe.unwrap_or(false)),
            ),
            (
                "limit",
                LogField::public_string(
                    request
                        .limit
                        .map(|limit| limit.to_string())
                        .unwrap_or_else(|| "none".to_string()),
                ),
            ),
        ]),
    );
    let cancel_requested = Arc::new(AtomicBool::new(false));
    {
        let mut slot = state
            .import_cancel_requested
            .lock()
            .expect("import cancel lock");
        *slot = Some(cancel_requested.clone());
    }

    if let Some(app) = weak.upgrade() {
        app.set_import_busy(true);
        app.set_import_canceling(false);
        app.set_status_message("Importing media".into());
        app.set_error_message(SharedString::new());
    }

    let progress_weak = weak.clone();
    let progress_state = state.clone();
    thread::spawn(move || {
        let mut progress = move |update| {
            publish_import_progress(
                progress_weak.clone(),
                progress_state.clone(),
                generation,
                update,
            );
        };
        let response = backend::import_source_with_cancel_and_progress(
            request,
            cancel_requested.clone(),
            &mut progress,
        );
        if state.import_generation.load(Ordering::SeqCst) != generation {
            diagnostics::diagnostic(
                "import",
                "import.staleResultDiscarded",
                diagnostics::fields([("generation", LogField::public_u64(generation))]),
            );
            return;
        }

        {
            let mut slot = state
                .import_cancel_requested
                .lock()
                .expect("import cancel lock");
            if slot
                .as_ref()
                .is_some_and(|token| Arc::ptr_eq(token, &cancel_requested))
            {
                *slot = None;
            }
        }

        match response {
            Ok(response) if cancel_requested.load(Ordering::SeqCst) => {
                diagnostics::info(
                    "import",
                    "import.canceled",
                    diagnostics::fields([("generation", LogField::public_u64(generation))]),
                );
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_import_busy(false);
                    app.set_import_canceling(false);
                    app.set_show_import_dialog(false);
                    app.set_status_message("Import canceled".into());
                    app.set_error_message(SharedString::new());
                });
            }
            Ok(response) => match backend::list_library() {
                Ok(library) => {
                    let message = format_import_message(&response);
                    let semantic_status_after_import = match backend::semantic_status() {
                        Ok(status) => Some(status),
                        Err(error) => {
                            diagnostics::warning(
                                "semantic",
                                "semantic.importStatusCheckFailed",
                                diagnostics::fields([
                                    ("generation", LogField::public_u64(generation)),
                                    ("error", LogField::error(format!("{error:#}"))),
                                ]),
                            );
                            None
                        }
                    };
                    let auto_refresh_semantic =
                        semantic_status_after_import.as_ref().is_some_and(|status| {
                            backend::semantic_auto_refresh_needed(status, library.media.len())
                        });
                    diagnostics::info(
                        "import",
                        "import.finished",
                        diagnostics::fields([
                            ("generation", LogField::public_u64(generation)),
                            ("summary", LogField::public_string(message.clone())),
                            ("mediaCount", LogField::public_usize(library.media.len())),
                            (
                                "collectionCount",
                                LogField::public_usize(library.collections.len()),
                            ),
                        ]),
                    );
                    let update = library_update(&library.media, &library.collections);
                    {
                        let mut scopes = state.scope_collection_ids.lock().expect("scope lock");
                        *scopes = update.scope_ids.clone();
                    }
                    let semantic_weak = weak.clone();
                    let semantic_settings_weak = settings_weak.clone();
                    let semantic_state = state.clone();
                    let _ = weak.upgrade_in_event_loop(move |app| {
                        if let Some(semantic_status) = semantic_status_after_import.as_ref() {
                            apply_semantic_status_to_app(&app, semantic_status);
                        }
                        apply_library_update(&app, update);
                        app.set_import_busy(false);
                        app.set_import_canceling(false);
                        app.set_show_import_dialog(false);
                        app.set_status_message(message.into());
                        app.set_error_message(SharedString::new());
                        app.set_import_input(SharedString::new());
                        app.set_import_title(SharedString::new());
                        app.set_whisper_model(SharedString::new());
                        if auto_refresh_semantic {
                            refresh_semantic_index_after_import(
                                semantic_weak,
                                semantic_settings_weak,
                                semantic_state,
                            );
                        }
                    });
                }
                Err(error) => {
                    diagnostics::warning(
                        "import",
                        "import.libraryRefreshAfterImportFailed",
                        diagnostics::fields([
                            ("generation", LogField::public_u64(generation)),
                            ("error", LogField::error(format!("{error:#}"))),
                        ]),
                    );
                    let message = format!("{error:#}");
                    let _ = weak.upgrade_in_event_loop(move |app| {
                        app.set_import_busy(false);
                        app.set_import_canceling(false);
                        app.set_error_message(message.into());
                        app.set_status_message(SharedString::new());
                    });
                }
            },
            Err(error) if backend::is_import_canceled(&error) => {
                diagnostics::info(
                    "import",
                    "import.canceled",
                    diagnostics::fields([("generation", LogField::public_u64(generation))]),
                );
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_import_busy(false);
                    app.set_import_canceling(false);
                    app.set_show_import_dialog(false);
                    app.set_status_message("Import canceled".into());
                    app.set_error_message(SharedString::new());
                });
            }
            Err(error) => {
                diagnostics::warning(
                    "import",
                    "import.failed",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("error", LogField::error(format!("{error:#}"))),
                    ]),
                );
                let message = format!("{error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_import_busy(false);
                    app.set_import_canceling(false);
                    app.set_error_message(message.into());
                    app.set_status_message(SharedString::new());
                });
            }
        }
    });
}

fn publish_import_progress(
    weak: Weak<AppWindow>,
    state: Arc<AppState>,
    generation: u64,
    update: backend::ImportProgress,
) {
    if state.import_generation.load(Ordering::SeqCst) != generation {
        return;
    }
    let label = format_import_progress(&update);
    let _ = weak.upgrade_in_event_loop(move |app| {
        if state.import_generation.load(Ordering::SeqCst) != generation {
            return;
        }
        app.set_status_message(label.into());
    });
}

fn format_import_progress(update: &backend::ImportProgress) -> String {
    if update.total == 0 {
        update.label.clone()
    } else {
        format!("{} ({}/{})", update.label, update.completed, update.total)
    }
}

fn request_cancel_import(weak: Weak<AppWindow>, state: Arc<AppState>) {
    let requested = {
        let slot = state
            .import_cancel_requested
            .lock()
            .expect("import cancel lock");
        if let Some(cancel_requested) = slot.as_ref() {
            cancel_requested.store(true, Ordering::SeqCst);
            true
        } else {
            false
        }
    };

    if requested {
        diagnostics::info("import", "import.cancelRequested", diagnostics::no_fields());
        if let Some(app) = weak.upgrade() {
            app.set_import_canceling(true);
            app.set_status_message("Canceling import".into());
            app.set_error_message(SharedString::new());
        }
    }
}

fn schedule_search(
    weak: Weak<AppWindow>,
    state: Arc<AppState>,
    snapshot: SearchSnapshot,
    delay: Duration,
    _auto_select_first: bool,
) {
    let generation = state.search_generation.fetch_add(1, Ordering::SeqCst) + 1;

    if snapshot.query.trim().is_empty() {
        state
            .library_answer_generation
            .fetch_add(1, Ordering::SeqCst);
        if let Some(app) = weak.upgrade() {
            clear_selected_result(&app);
            clear_library_answer(&app);
            app.set_results(model(Vec::<ResultRowData>::new()));
            app.set_result_tab_index(0);
            app.set_search_busy(false);
            app.set_status_message(SharedString::new());
            app.set_error_message(SharedString::new());
        }
        return;
    }

    if let Some(app) = weak.upgrade() {
        app.set_result_tab_index(0);
        app.set_expanded_answer_detail_row_index(-1);
        app.set_expanded_answer_detail_segment_id(0);
        app.set_answer_detail_viewport_y(0.0);
        app.set_search_busy(true);
        app.set_status_message("Searching".into());
        app.set_error_message(SharedString::new());
        clear_library_answer(&app);
    }

    diagnostics::info(
        "search",
        "search.started",
        diagnostics::fields([
            ("generation", LogField::public_u64(generation)),
            ("query", LogField::query(snapshot.query.clone())),
            ("mode", LogField::public_string(snapshot.mode.clone())),
            (
                "profile",
                LogField::public_string(snapshot.profile.clone().unwrap_or_default()),
            ),
            ("offline", LogField::public_bool(snapshot.offline)),
            (
                "collectionId",
                LogField::public_string(
                    snapshot
                        .collection_id
                        .map(|id| id.to_string())
                        .unwrap_or_else(|| "all".to_string()),
                ),
            ),
        ]),
    );

    thread::spawn(move || {
        if !delay.is_zero() {
            thread::sleep(delay);
        }
        if state.search_generation.load(Ordering::SeqCst) != generation {
            diagnostics::diagnostic(
                "search",
                "search.staleBeforeRun",
                diagnostics::fields([("generation", LogField::public_u64(generation))]),
            );
            return;
        }

        let open_context_seconds = snapshot.open_context_seconds;
        let answer_snapshot = snapshot.clone();
        let response = backend::search(backend::SearchRequest {
            query: snapshot.query.clone(),
            mode: snapshot.mode.clone(),
            profile: snapshot.profile.clone(),
            explain: snapshot.explain,
            offline: snapshot.offline,
            media_id: None,
            collection_id: snapshot.collection_id,
            limit: 30,
        });

        if state.search_generation.load(Ordering::SeqCst) != generation {
            diagnostics::diagnostic(
                "search",
                "search.staleAfterRun",
                diagnostics::fields([("generation", LogField::public_u64(generation))]),
            );
            return;
        }

        match response {
            Ok(results) => {
                diagnostics::info(
                    "search",
                    "search.finished",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("resultCount", LogField::public_usize(results.len())),
                    ]),
                );
                let answer_limit = if results.is_empty() {
                    0
                } else {
                    results.len().min(5)
                };
                let rows = result_rows(&results, open_context_seconds);
                let state_for_transcript = state.clone();
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state_for_transcript
                        .search_generation
                        .load(Ordering::SeqCst)
                        != generation
                    {
                        return;
                    }
                    app.set_results(model(rows));
                    app.set_result_tab_index(0);
                    app.set_search_busy(false);
                    app.set_status_message(SharedString::new());
                    app.set_error_message(SharedString::new());
                    clear_selected_result(&app);
                });
                if answer_limit > 0 {
                    load_library_answer(
                        weak.clone(),
                        state.clone(),
                        answer_snapshot,
                        generation,
                        answer_limit,
                    );
                }
            }
            Err(error) => {
                diagnostics::warning(
                    "search",
                    "search.failed",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("error", LogField::error(format!("{error:#}"))),
                    ]),
                );
                let message = format!("{error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_search_busy(false);
                    app.set_error_message(message.into());
                    app.set_status_message(SharedString::new());
                    clear_library_answer(&app);
                });
            }
        }
    });
}

fn load_library_answer(
    weak: Weak<AppWindow>,
    state: Arc<AppState>,
    snapshot: SearchSnapshot,
    search_generation: u64,
    limit: usize,
) {
    let answer_generation = state
        .library_answer_generation
        .fetch_add(1, Ordering::SeqCst)
        + 1;

    state.library_answer_citations.lock().unwrap().clear();

    let state_for_busy = state.clone();
    let _ = weak.upgrade_in_event_loop(move |app| {
        if state_for_busy.search_generation.load(Ordering::SeqCst) != search_generation
            || state_for_busy
                .library_answer_generation
                .load(Ordering::SeqCst)
                != answer_generation
        {
            return;
        }
        app.set_library_answer_busy(true);
        app.set_library_answer(SharedString::new());
        app.set_library_answer_model(SharedString::new());
        app.set_library_answer_weak_evidence(false);
        app.set_library_answer_citation_summary(SharedString::new());
        app.set_library_answer_citations(model(Vec::<AnswerCitationRowData>::new()));
        app.set_library_answer_detail_rows(model(Vec::<AnswerDetailRowData>::new()));
        app.set_expanded_answer_detail_row_index(-1);
        app.set_expanded_answer_detail_segment_id(0);
        app.set_answer_detail_viewport_y(0.0);
    });

    diagnostics::info(
        "answer",
        "answer.started",
        diagnostics::fields([
            ("searchGeneration", LogField::public_u64(search_generation)),
            ("answerGeneration", LogField::public_u64(answer_generation)),
            ("query", LogField::query(snapshot.query.clone())),
            (
                "collectionId",
                LogField::public_string(
                    snapshot
                        .collection_id
                        .map(|id| id.to_string())
                        .unwrap_or_else(|| "all".to_string()),
                ),
            ),
            ("limit", LogField::public_usize(limit)),
        ]),
    );

    thread::spawn(move || {
        let open_context_seconds = snapshot.open_context_seconds;
        let response = backend::ask_library(backend::LibraryAskRequest {
            question: snapshot.query,
            profile: snapshot.profile,
            offline: snapshot.offline,
            media_id: None,
            collection_id: snapshot.collection_id,
            limit,
            allow_degraded: true,
            use_local_llm: true,
            context_before_ms: 30_000,
            context_after_ms: 30_000,
            evidence_limit: limit,
        });
        if state.search_generation.load(Ordering::SeqCst) != search_generation
            || state.library_answer_generation.load(Ordering::SeqCst) != answer_generation
        {
            diagnostics::diagnostic(
                "answer",
                "answer.staleResultDiscarded",
                diagnostics::fields([
                    ("searchGeneration", LogField::public_u64(search_generation)),
                    ("answerGeneration", LogField::public_u64(answer_generation)),
                ]),
            );
            return;
        }

        match response {
            Ok(response) => {
                let model_label = library_answer_model_label(&response);
                diagnostics::info(
                    "answer",
                    "answer.finished",
                    diagnostics::fields([
                        ("searchGeneration", LogField::public_u64(search_generation)),
                        ("answerGeneration", LogField::public_u64(answer_generation)),
                        ("model", LogField::public_string(model_label.clone())),
                        (
                            "weakEvidence",
                            LogField::public_bool(response.weak_evidence),
                        ),
                        ("degraded", LogField::public_bool(response.degraded)),
                        (
                            "citationCount",
                            LogField::public_usize(response.citations.len()),
                        ),
                        (
                            "evidenceCount",
                            LogField::public_usize(response.evidence.len()),
                        ),
                        (
                            "warnings",
                            LogField::public_string_array(response.search_warnings.clone()),
                        ),
                    ]),
                );
                let citations = response.citations.clone();
                let citation_rows = answer_citation_rows(&citations, open_context_seconds);
                let detail_rows = answer_detail_rows(&response, open_context_seconds);
                *state.library_answer_citations.lock().unwrap() = citations;
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state.search_generation.load(Ordering::SeqCst) != search_generation
                        || state.library_answer_generation.load(Ordering::SeqCst)
                            != answer_generation
                    {
                        return;
                    }
                    app.set_library_answer(response.answer.into());
                    app.set_library_answer_model(model_label.into());
                    app.set_library_answer_weak_evidence(response.weak_evidence);
                    app.set_library_answer_citation_summary(response.citation_summary.into());
                    app.set_library_answer_citations(model(citation_rows));
                    app.set_library_answer_detail_rows(model(detail_rows));
                    app.set_expanded_answer_detail_row_index(-1);
                    app.set_expanded_answer_detail_segment_id(0);
                    app.set_answer_detail_viewport_y(0.0);
                    app.set_library_answer_busy(false);
                });
            }
            Err(error) => {
                diagnostics::warning(
                    "answer",
                    "answer.failed",
                    diagnostics::fields([
                        ("searchGeneration", LogField::public_u64(search_generation)),
                        ("answerGeneration", LogField::public_u64(answer_generation)),
                        ("error", LogField::error(format!("{error:#}"))),
                    ]),
                );
                let message = format!("Answer unavailable: {error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state.search_generation.load(Ordering::SeqCst) != search_generation
                        || state.library_answer_generation.load(Ordering::SeqCst)
                            != answer_generation
                    {
                        return;
                    }
                    app.set_library_answer(message.clone().into());
                    app.set_library_answer_model("Top evidence".into());
                    app.set_library_answer_weak_evidence(true);
                    app.set_library_answer_citation_summary(SharedString::new());
                    app.set_library_answer_citations(model(Vec::<AnswerCitationRowData>::new()));
                    app.set_library_answer_detail_rows(model(answer_detail_rows_from_message(
                        &message,
                    )));
                    app.set_expanded_answer_detail_row_index(-1);
                    app.set_expanded_answer_detail_segment_id(0);
                    app.set_library_answer_busy(false);
                });
            }
        }
    });
}

fn library_answer_model_label(response: &backend::LibraryAskResponse) -> String {
    let mut parts = vec![response.model_key.clone()];
    if response.degraded {
        parts.push("lexical fallback".to_string());
    }
    parts.join(" · ")
}

fn load_transcript(weak: Weak<AppWindow>, state: Arc<AppState>, media_id: i64) {
    let generation = state.transcript_generation.fetch_add(1, Ordering::SeqCst) + 1;
    diagnostics::info(
        "transcript",
        "transcript.loadStarted",
        diagnostics::fields([
            ("generation", LogField::public_u64(generation)),
            ("mediaId", LogField::public_i64(media_id)),
        ]),
    );

    if let Some(app) = weak.upgrade() {
        app.set_transcript_busy(true);
        app.set_transcript_rows(model(Vec::<TranscriptRowData>::new()));
    }

    thread::spawn(move || {
        let response = backend::get_transcript(media_id);
        if state.transcript_generation.load(Ordering::SeqCst) != generation {
            return;
        }
        match response {
            Ok(transcript) => {
                diagnostics::info(
                    "transcript",
                    "transcript.loadFinished",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("mediaId", LogField::public_i64(media_id)),
                        ("cueCount", LogField::public_usize(transcript.cues.len())),
                    ]),
                );
                let rows = transcript_rows(&transcript.cues);
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state.transcript_generation.load(Ordering::SeqCst) != generation {
                        return;
                    }
                    app.set_transcript_title(transcript.title.into());
                    app.set_transcript_rows(model(rows));
                    app.set_transcript_busy(false);
                });
            }
            Err(error) => {
                diagnostics::warning(
                    "transcript",
                    "transcript.loadFailed",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("mediaId", LogField::public_i64(media_id)),
                        ("error", LogField::error(format!("{error:#}"))),
                    ]),
                );
                let message = format!("{error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_error_message(message.into());
                    app.set_transcript_busy(false);
                });
            }
        }
    });
}

fn load_transcript_context(
    weak: Weak<AppWindow>,
    state: Arc<AppState>,
    media_id: i64,
    hit_start: TimeMs,
    hit_end: TimeMs,
) {
    let generation = state.transcript_generation.fetch_add(1, Ordering::SeqCst) + 1;
    diagnostics::info(
        "transcript",
        "transcript.contextLoadStarted",
        diagnostics::fields([
            ("generation", LogField::public_u64(generation)),
            ("mediaId", LogField::public_i64(media_id)),
            ("hitStartMs", LogField::public_i64(hit_start.0)),
            ("hitEndMs", LogField::public_i64(hit_end.0)),
        ]),
    );

    if let Some(app) = weak.upgrade() {
        app.set_transcript_busy(true);
        app.set_transcript_rows(model(Vec::<TranscriptRowData>::new()));
    }

    thread::spawn(move || {
        let response = backend::get_transcript(media_id);
        if state.transcript_generation.load(Ordering::SeqCst) != generation {
            return;
        }
        match response {
            Ok(transcript) => {
                diagnostics::info(
                    "transcript",
                    "transcript.contextLoadFinished",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("mediaId", LogField::public_i64(media_id)),
                        ("cueCount", LogField::public_usize(transcript.cues.len())),
                    ]),
                );
                let rows = transcript_context_rows(&transcript.cues, hit_start, hit_end, 30_000);
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state.transcript_generation.load(Ordering::SeqCst) != generation {
                        return;
                    }
                    app.set_transcript_title(transcript.title.into());
                    app.set_transcript_rows(model(rows));
                    app.set_transcript_busy(false);
                });
            }
            Err(error) => {
                diagnostics::warning(
                    "transcript",
                    "transcript.contextLoadFailed",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("mediaId", LogField::public_i64(media_id)),
                        ("error", LogField::error(format!("{error:#}"))),
                    ]),
                );
                let message = format!("{error:#}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_error_message(message.into());
                    app.set_transcript_busy(false);
                });
            }
        }
    });
}

#[cfg(feature = "local-llm")]
fn load_clip_context(
    weak: Weak<AppWindow>,
    state: Arc<AppState>,
    request: backend::ClipContextRequest,
) {
    let generation = state.clip_context_generation.fetch_add(1, Ordering::SeqCst) + 1;
    diagnostics::info(
        "clipContext",
        "clipContext.started",
        diagnostics::fields([
            ("generation", LogField::public_u64(generation)),
            ("query", LogField::query(request.query.clone())),
            ("segmentId", LogField::public_i64(request.segment_id)),
            ("mediaId", LogField::public_i64(request.media_id)),
        ]),
    );

    if let Some(app) = weak.upgrade() {
        app.set_clip_context_busy(true);
        app.set_clip_context_answer(SharedString::new());
        app.set_clip_context_model(SharedString::new());
    }

    thread::spawn(move || {
        let response = backend::synthesize_clip_context(request);
        if state.clip_context_generation.load(Ordering::SeqCst) != generation {
            return;
        }
        match response {
            Ok(response) => {
                let backend::ClipContextResponse {
                    answer,
                    model_key,
                    weak_evidence,
                    diagnostic,
                } = response;
                diagnostics::info(
                    "clipContext",
                    "clipContext.finished",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("model", LogField::public_string(model_key.clone())),
                        ("weakEvidence", LogField::public_bool(weak_evidence)),
                        (
                            "diagnostic",
                            LogField::error(diagnostic.clone().unwrap_or_default()),
                        ),
                    ]),
                );
                let model = if weak_evidence {
                    format!("{model_key} · weak evidence")
                } else {
                    model_key
                };
                let diagnostic = diagnostic.unwrap_or_default();
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state.clip_context_generation.load(Ordering::SeqCst) != generation {
                        return;
                    }
                    app.set_clip_context_answer(answer.into());
                    app.set_clip_context_model(model.into());
                    app.set_clip_context_busy(false);
                    app.set_status_message(diagnostic.into());
                });
            }
            Err(error) => {
                diagnostics::warning(
                    "clipContext",
                    "clipContext.failed",
                    diagnostics::fields([
                        ("generation", LogField::public_u64(generation)),
                        ("error", LogField::error(format!("{error:#}"))),
                    ]),
                );
                let detail = format!("{error:#}");
                let status = format!("Clip context diagnostic: {detail}");
                let _ = weak.upgrade_in_event_loop(move |app| {
                    if state.clip_context_generation.load(Ordering::SeqCst) != generation {
                        return;
                    }
                    app.set_clip_context_answer(
                        "No retrieved evidence was available to answer from the local index."
                            .into(),
                    );
                    app.set_clip_context_model("Evidence-only context".into());
                    app.set_clip_context_busy(false);
                    app.set_status_message(status.into());
                });
            }
        }
    });
}

#[cfg(not(feature = "local-llm"))]
fn load_clip_context(
    weak: Weak<AppWindow>,
    state: Arc<AppState>,
    request: backend::ClipContextRequest,
) {
    state.clip_context_generation.fetch_add(1, Ordering::SeqCst);
    if let Some(app) = weak.upgrade() {
        app.set_clip_context_busy(false);
        app.set_clip_context_answer(
            format!(
                "The strongest retrieved evidence is in {} at {}. See segment {}.",
                request.title, request.timestamp, request.segment_id
            )
            .into(),
        );
        app.set_clip_context_model("Evidence-only context".into());
    }
}

fn run_open_media(weak: Weak<AppWindow>, media_id: i64) {
    run_open_media_at(weak, media_id, "00:00".to_string());
}

fn run_open_media_at(weak: Weak<AppWindow>, media_id: i64, timestamp: String) {
    diagnostics::info(
        "open",
        "open.mediaStarted",
        diagnostics::fields([
            ("mediaId", LogField::public_i64(media_id)),
            ("timestamp", LogField::public_string(timestamp.clone())),
        ]),
    );
    if let Some(app) = weak.upgrade() {
        app.set_status_message("Opening media".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || match backend::open_media(media_id, &timestamp) {
        Ok(response) => {
            diagnostics::info(
                "open",
                "open.mediaFinished",
                diagnostics::fields([
                    ("mediaId", LogField::public_i64(media_id)),
                    ("target", LogField::private(response.target.clone())),
                    (
                        "timestamp",
                        LogField::public_string(response.timestamp.clone()),
                    ),
                ]),
            );
            let message = format!("Opened {} at {}", response.target, response.timestamp);
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_status_message(message.into());
            });
        }
        Err(error) => {
            diagnostics::warning(
                "open",
                "open.mediaFailed",
                diagnostics::fields([
                    ("mediaId", LogField::public_i64(media_id)),
                    ("timestamp", LogField::public_string(timestamp.clone())),
                    ("error", LogField::error(format!("{error:#}"))),
                ]),
            );
            let message = format!("{error:#}");
            let _ = weak.upgrade_in_event_loop(move |app| {
                app.set_error_message(message.into());
                app.set_status_message(SharedString::new());
            });
        }
    });
}

fn copy_selected_url(app: &AppWindow) {
    let url = app.get_selected_url().to_string();
    if url.is_empty() {
        return;
    }

    match ClipboardContext::new().and_then(|mut clipboard| clipboard.set_contents(url.clone())) {
        Ok(()) => {
            app.set_status_message("Copied URL".into());
            app.set_error_message(SharedString::new());
            record_search_feedback_best_effort(
                app.get_search_query().to_string(),
                Some(i64::from(app.get_selected_segment_id())),
                i64::from(app.get_selected_media_id()),
                "copied_url",
            );
        }
        Err(error) => {
            app.set_error_message(format!("Failed to copy URL: {error}").into());
            app.set_status_message(SharedString::new());
        }
    }
}

fn copy_library_answer_citation_url(app: &AppWindow, citation: backend::LibraryAnswerCitation) {
    let url = citation_open_url(&citation, app.get_open_context_seconds());
    if url.is_empty() {
        return;
    }

    match ClipboardContext::new().and_then(|mut clipboard| clipboard.set_contents(url)) {
        Ok(()) => {
            app.set_status_message("Copied citation URL".into());
            app.set_error_message(SharedString::new());
            record_search_feedback_best_effort(
                app.get_search_query().to_string(),
                Some(citation.segment_id),
                citation.media_id,
                "copied_answer_citation_url",
            );
        }
        Err(error) => {
            app.set_error_message(format!("Failed to copy citation URL: {error}").into());
            app.set_status_message(SharedString::new());
        }
    }
}

fn record_search_feedback_best_effort(
    query: String,
    segment_id: Option<i64>,
    media_id: i64,
    action: &'static str,
) {
    if query.trim().is_empty() || media_id <= 0 {
        return;
    }
    let segment_id = segment_id.filter(|id| *id > 0);
    thread::spawn(move || {
        if let Err(error) = backend::record_search_feedback(backend::SearchFeedbackRequest {
            query,
            segment_id,
            media_id: Some(media_id),
            action: action.to_string(),
            metadata_json: None,
        }) {
            diagnostics::warning(
                "feedback",
                "feedback.recordFailed",
                diagnostics::fields([
                    ("action", LogField::public_string(action)),
                    ("mediaId", LogField::public_i64(media_id)),
                    ("error", LogField::error(format!("{error:#}"))),
                ]),
            );
        }
    });
}

struct ExportJob {
    media_id: i64,
    format: String,
    cleanup_enabled: bool,
    cleanup_command: String,
    cleanup_args: String,
    cleanup_model: String,
    path: std::path::PathBuf,
}

fn run_export(weak: Weak<AppWindow>, job: ExportJob) {
    diagnostics::info(
        "export",
        "export.transcriptStarted",
        diagnostics::fields([
            ("mediaId", LogField::public_i64(job.media_id)),
            ("format", LogField::public_string(job.format.clone())),
            (
                "path",
                LogField::path(job.path.to_string_lossy().into_owned()),
            ),
        ]),
    );
    if let Some(app) = weak.upgrade() {
        app.set_status_message("Exporting transcript".into());
        app.set_error_message(SharedString::new());
    }

    thread::spawn(move || {
        let cleanup_command = job
            .cleanup_enabled
            .then_some(job.cleanup_command)
            .and_then(non_empty);
        let cleanup_model = job
            .cleanup_enabled
            .then_some(job.cleanup_model)
            .and_then(non_empty);
        let cleanup_args = if job.cleanup_enabled {
            split_args(&job.cleanup_args)
        } else {
            Vec::new()
        };
        let result = backend::render_transcript_format(
            job.media_id,
            &job.format,
            cleanup_command,
            cleanup_args,
            cleanup_model,
        )
        .and_then(|content| {
            std::fs::write(&job.path, content)
                .map(|_| job.path)
                .map_err(anyhow::Error::from)
        });

        match result {
            Ok(path) => {
                diagnostics::info(
                    "export",
                    "export.transcriptFinished",
                    diagnostics::fields([(
                        "path",
                        LogField::path(path.to_string_lossy().into_owned()),
                    )]),
                );
                let message = format!("Exported {}", path.display());
                let _ = weak.upgrade_in_event_loop(move |app| {
                    app.set_status_message(message.into());
                    app.set_error_message(SharedString::new());
                });
            }
            Err(error) => {
                diagnostics::warning(
                    "export",
                    "export.transcriptFailed",
                    diagnostics::fields([("error", LogField::error(format!("{error:#}")))]),
                );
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
    let profile = non_empty(app.get_semantic_profile().to_string());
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
        open_context_seconds: app.get_open_context_seconds(),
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
    app.set_transcript_rows(model(Vec::<TranscriptRowData>::new()));
    app.set_media(model(Vec::<MediaRowData>::new()));
    app.set_collections(model(Vec::<CollectionRowData>::new()));
    app.set_scope_options(model(vec![SharedString::from("All indexed media")]));
    clear_library_answer(app);
}

fn sync_settings_from_app(app: &AppWindow, settings: &SettingsWindow) {
    settings.set_theme_index(app.get_theme_index());
    settings.set_search_mode_index(app.get_search_mode_index());
    settings.set_semantic_profile(app.get_semantic_profile());
    settings.set_semantic_profile_options(app.get_semantic_profile_options());
    settings.set_semantic_profile_index(app.get_semantic_profile_index());
    settings.set_explain_search(app.get_explain_search());
    settings.set_offline_search(app.get_offline_search());
    settings.set_open_context_seconds(app.get_open_context_seconds());
    settings.set_export_format_index(app.get_export_format_index());
    settings.set_cleanup_enabled(app.get_cleanup_enabled());
    settings.set_cleanup_command(app.get_cleanup_command());
    settings.set_cleanup_args(app.get_cleanup_args());
    settings.set_cleanup_model(app.get_cleanup_model());
    let database_path = app.get_database_path();
    settings.set_database_display_path(settings_display_path(database_path.as_str()).into());
    settings.set_database_path(database_path);
    let data_dir = app.get_data_dir();
    settings.set_data_dir_display_path(settings_display_path(data_dir.as_str()).into());
    settings.set_data_dir(data_dir);
    let diagnostic_log_dir = app.get_diagnostic_log_dir();
    settings
        .set_diagnostic_log_display_path(settings_display_path(diagnostic_log_dir.as_str()).into());
    settings.set_diagnostic_log_dir(diagnostic_log_dir);
    settings.set_ytdlp_status(app.get_ytdlp_status());
    settings.set_ytdlp_available(app.get_ytdlp_available());
    settings.set_ffmpeg_status(app.get_ffmpeg_status());
    settings.set_ffmpeg_available(app.get_ffmpeg_available());
    settings.set_semantic_status(app.get_semantic_status());
    settings.set_semantic_status_badge(app.get_semantic_status_badge());
    settings.set_semantic_status_tone(app.get_semantic_status_tone());
    settings.set_semantic_action_label(app.get_semantic_action_label());
    settings.set_semantic_busy(app.get_semantic_busy());
    settings.set_semantic_progress_visible(app.get_semantic_progress_visible());
    settings.set_semantic_progress_label(app.get_semantic_progress_label());
    settings.set_semantic_progress_fraction(app.get_semantic_progress_fraction());
    settings.set_speaker_source_status(app.get_speaker_source_status());
    settings.set_speaker_source_status_badge(app.get_speaker_source_status_badge());
    settings.set_speaker_source_status_tone(app.get_speaker_source_status_tone());
    settings.set_local_llm_status(app.get_local_llm_status());
    settings.set_local_llm_provider(app.get_local_llm_provider());
    settings.set_local_llm_model(app.get_local_llm_model());
    settings.set_local_llm_model_options(app.get_local_llm_model_options());
    settings.set_local_llm_model_index(app.get_local_llm_model_index());
    settings.set_local_llm_running(app.get_local_llm_running());
    settings.set_local_llm_model_installed(app.get_local_llm_model_installed());
    settings.set_local_llm_ready(app.get_local_llm_ready());
    settings.set_local_llm_status_badge(app.get_local_llm_status_badge());
    settings.set_local_llm_status_tone(app.get_local_llm_status_tone());
    settings.set_local_llm_busy(app.get_local_llm_busy());
}

fn apply_settings_to_app(app: &AppWindow, settings: &SettingsWindow) {
    app.set_theme_index(settings.get_theme_index());
    app.set_search_mode_index(settings.get_search_mode_index());
    app.set_semantic_profile(settings.get_semantic_profile());
    app.set_semantic_profile_index(settings.get_semantic_profile_index());
    app.set_explain_search(settings.get_explain_search());
    app.set_offline_search(settings.get_offline_search());
    app.set_open_context_seconds(settings.get_open_context_seconds());
    app.set_export_format_index(settings.get_export_format_index());
    app.set_cleanup_enabled(settings.get_cleanup_enabled());
    app.set_cleanup_command(settings.get_cleanup_command());
    app.set_cleanup_args(settings.get_cleanup_args());
    app.set_cleanup_model(settings.get_cleanup_model());
    app.set_local_llm_model(settings.get_local_llm_model());
    app.set_local_llm_model_index(settings.get_local_llm_model_index());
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

fn result_rows(results: &[SearchResult], open_context_seconds: i32) -> Vec<ResultRowData> {
    results
        .iter()
        .enumerate()
        .map(|(index, result)| {
            let open_timestamp = result_open_timestamp(result, open_context_seconds);
            let open_url = result_open_url(result, open_context_seconds);
            let snippet = parse_snippet_match_for_terms(&result.snippet, &result.matched_terms);
            let embed_candidate = if open_url.is_empty() {
                result.source_url.as_deref().unwrap_or_default()
            } else {
                open_url.as_str()
            };
            let embed_url = youtube_embed_url(embed_candidate, open_timestamp).unwrap_or_default();
            ResultRowData {
                index: slint_int(index as i64),
                segment_id: result.segment_id.0 as i32,
                media_id: result.media_id.0 as i32,
                start_ms: slint_int(result.start_ms.0),
                end_ms: slint_int(result.end_ms.0),
                title: result.title.clone().into(),
                timestamp: result.timestamp.clone().into(),
                open_timestamp: open_timestamp.format_display().into(),
                url: open_url.into(),
                chapter_title: result.chapter_title.clone().unwrap_or_default().into(),
                chapter_timestamp: result
                    .chapter_start_ms
                    .map(|time| time.format_display())
                    .unwrap_or_default()
                    .into(),
                chapter_url: result.chapter_open_url.clone().unwrap_or_default().into(),
                snippet: snippet.plain.clone().into(),
                snippet_plain: snippet.plain.into(),
                snippet_before: snippet.before.into(),
                snippet_match: snippet.match_text.into(),
                snippet_after: snippet.after.into(),
                meta: result_meta(result).into(),
                score: format!("{:.2}", result.score).into(),
                has_embed: !embed_url.is_empty(),
                embed_url: embed_url.into(),
            }
        })
        .collect()
}

fn answer_citation_rows(
    citations: &[backend::LibraryAnswerCitation],
    open_context_seconds: i32,
) -> Vec<AnswerCitationRowData> {
    citations
        .iter()
        .map(|citation| AnswerCitationRowData {
            evidence_id: citation.evidence_id.clone().into(),
            segment_id: slint_int(citation.segment_id),
            media_id: slint_int(citation.media_id),
            title: citation.title.clone().into(),
            timestamp: citation.timestamp.clone().into(),
            start_ms: slint_int(citation.start_ms),
            end_ms: slint_int(citation.end_ms),
            open_url: citation_open_url(citation, open_context_seconds).into(),
        })
        .collect()
}

fn answer_detail_rows(
    response: &backend::LibraryAskResponse,
    open_context_seconds: i32,
) -> Vec<AnswerDetailRowData> {
    let mut rows = Vec::new();
    let evidence_text_by_id = response
        .evidence
        .iter()
        .map(|evidence| {
            (
                evidence.evidence_id.clone(),
                plain_evidence_text(&evidence.snippet),
            )
        })
        .collect::<std::collections::HashMap<_, _>>();
    let citation_index_by_id = response
        .citations
        .iter()
        .enumerate()
        .map(|(index, citation)| (citation.evidence_id.clone(), index))
        .collect::<std::collections::HashMap<_, _>>();
    let mut inserted_evidence_ids = Vec::<String>::new();

    if response.answer_sections.is_empty() {
        for paragraph in answer_paragraphs(&response.answer) {
            push_answer_paragraph_row(&mut rows, paragraph, "");
        }
    } else {
        for section in &response.answer_sections {
            let section_evidence_ids = section
                .evidence_ids
                .iter()
                .filter(|evidence_id| citation_index_by_id.contains_key(*evidence_id))
                .collect::<Vec<_>>();
            push_answer_paragraph_row(
                &mut rows,
                section.text.clone(),
                section_evidence_ids
                    .first()
                    .map(|evidence_id| evidence_id.as_str())
                    .unwrap_or_default(),
            );
            for evidence_id in section_evidence_ids {
                if inserted_evidence_ids.iter().any(|seen| seen == evidence_id) {
                    continue;
                }
                let Some(citation_index) = citation_index_by_id.get(evidence_id).copied() else {
                    continue;
                };
                push_answer_evidence_row(
                    &mut rows,
                    citation_index,
                    &response.citations[citation_index],
                    evidence_text_by_id.get(evidence_id).map(String::as_str),
                    open_context_seconds,
                );
                inserted_evidence_ids.push(evidence_id.clone());
            }
        }
    }

    for (citation_index, citation) in response.citations.iter().enumerate() {
        if inserted_evidence_ids
            .iter()
            .any(|seen| seen == &citation.evidence_id)
        {
            continue;
        }
        push_answer_evidence_row(
            &mut rows,
            citation_index,
            citation,
            evidence_text_by_id
                .get(&citation.evidence_id)
                .map(String::as_str),
            open_context_seconds,
        );
    }

    rows
}

fn answer_detail_rows_from_message(message: &str) -> Vec<AnswerDetailRowData> {
    let mut rows = Vec::new();
    for paragraph in answer_paragraphs(message) {
        push_answer_paragraph_row(&mut rows, paragraph, "");
    }
    rows
}

fn push_answer_paragraph_row(rows: &mut Vec<AnswerDetailRowData>, text: String, evidence_id: &str) {
    if text.trim().is_empty() {
        return;
    }
    rows.push(AnswerDetailRowData {
        row_index: slint_int(rows.len() as i64),
        kind: 0,
        citation_index: -1,
        evidence_id: evidence_id.to_string().into(),
        text: text.into(),
        title: SharedString::new(),
        timestamp: SharedString::new(),
        segment_id: 0,
        media_id: 0,
        start_ms: 0,
        end_ms: 0,
        open_url: SharedString::new(),
        embed_url: SharedString::new(),
        has_embed: false,
    });
}

fn push_answer_evidence_row(
    rows: &mut Vec<AnswerDetailRowData>,
    citation_index: usize,
    citation: &backend::LibraryAnswerCitation,
    evidence_text: Option<&str>,
    open_context_seconds: i32,
) {
    let open_timestamp = citation_open_timestamp(citation, open_context_seconds);
    let open_url = citation_open_url(citation, open_context_seconds);
    let embed_url = youtube_embed_url(&open_url, open_timestamp).unwrap_or_default();
    rows.push(AnswerDetailRowData {
        row_index: slint_int(rows.len() as i64),
        kind: 1,
        citation_index: slint_int(citation_index as i64),
        evidence_id: citation.evidence_id.clone().into(),
        text: evidence_text.unwrap_or("").to_string().into(),
        title: citation.title.clone().into(),
        timestamp: citation.timestamp.clone().into(),
        segment_id: slint_int(citation.segment_id),
        media_id: slint_int(citation.media_id),
        start_ms: slint_int(citation.start_ms),
        end_ms: slint_int(citation.end_ms),
        open_url: open_url.into(),
        has_embed: !embed_url.is_empty(),
        embed_url: embed_url.into(),
    });
}

fn answer_paragraphs(answer: &str) -> Vec<String> {
    answer
        .split("\n\n")
        .flat_map(split_answer_block)
        .map(|paragraph| paragraph.trim().to_string())
        .filter(|paragraph| !paragraph.is_empty())
        .collect()
}

fn split_answer_block(block: &str) -> Vec<String> {
    let trimmed = block.trim();
    if trimmed.chars().count() <= 240 {
        return vec![trimmed.to_string()];
    }

    let mut paragraphs = Vec::new();
    let mut start = 0;
    for (index, ch) in trimmed.char_indices() {
        if index.saturating_sub(start) < 190 || !matches!(ch, '.' | '!' | '?') {
            continue;
        }
        let end = index + ch.len_utf8();
        paragraphs.push(trimmed[start..end].trim().to_string());
        start = end;
        while trimmed[start..].starts_with(' ') {
            start += 1;
        }
    }
    if start < trimmed.len() {
        paragraphs.push(trimmed[start..].trim().to_string());
    }
    paragraphs
}

fn plain_evidence_text(snippet: &str) -> String {
    snippet
        .replace("[[", "")
        .replace("]]", "")
        .split_whitespace()
        .collect::<Vec<_>>()
        .join(" ")
}

fn citation_open_timestamp(
    citation: &backend::LibraryAnswerCitation,
    open_context_seconds: i32,
) -> TimeMs {
    let context_ms = i64::from(open_context_seconds.clamp(0, 30)) * 1_000;
    let bounded_start = citation.start_ms.saturating_sub(context_ms);
    TimeMs(bounded_start.max(citation.context_start_ms).max(0))
}

fn citation_open_url(
    citation: &backend::LibraryAnswerCitation,
    open_context_seconds: i32,
) -> String {
    let Some(url) = &citation.open_url else {
        return String::new();
    };
    retime_url(url, citation_open_timestamp(citation, open_context_seconds))
}

fn result_open_timestamp(result: &SearchResult, open_context_seconds: i32) -> TimeMs {
    let context_ms = i64::from(open_context_seconds.clamp(0, 30)) * 1_000;
    let bounded_start = result.start_ms.0.saturating_sub(context_ms);
    TimeMs(bounded_start.max(result.context_start_ms.0).max(0))
}

fn result_open_url(result: &SearchResult, open_context_seconds: i32) -> String {
    let Some(url) = &result.open_url else {
        return String::new();
    };
    retime_url(url, result_open_timestamp(result, open_context_seconds))
}

fn retime_url(url: &str, timestamp: TimeMs) -> String {
    let new_time = format!("t={}s", timestamp.seconds_floor());
    for marker in ["?t=", "&t="] {
        if let Some(index) = url.find(marker) {
            let value_start = index + marker.len();
            let value_end = url[value_start..]
                .find('&')
                .map(|offset| value_start + offset)
                .unwrap_or(url.len());
            let mut retimed = String::with_capacity(url.len() + new_time.len());
            retimed.push_str(&url[..index + 1]);
            retimed.push_str(&new_time);
            retimed.push_str(&url[value_end..]);
            return retimed;
        }
    }

    let separator = if url.contains('?') { '&' } else { '?' };
    format!("{url}{separator}{new_time}")
}

fn transcript_rows(cues: &[backend::TranscriptCueDto]) -> Vec<TranscriptRowData> {
    cues.iter()
        .map(|cue| TranscriptRowData {
            timestamp: cue.timestamp.clone().into(),
            text: cue.text.clone().into(),
            is_hit: false,
        })
        .collect()
}

fn transcript_context_rows(
    cues: &[backend::TranscriptCueDto],
    hit_start: TimeMs,
    hit_end: TimeMs,
    context_ms: i64,
) -> Vec<TranscriptRowData> {
    let window_start = hit_start.0.saturating_sub(context_ms).max(0);
    let window_end = hit_end.0.saturating_add(context_ms).max(window_start);
    let mut rows = cues
        .iter()
        .filter(|cue| cue.end_ms >= window_start && cue.start_ms <= window_end)
        .map(|cue| {
            let is_hit = cue.start_ms <= hit_end.0 && cue.end_ms >= hit_start.0;
            TranscriptRowData {
                timestamp: cue.timestamp.clone().into(),
                text: cue.text.clone().into(),
                is_hit,
            }
        })
        .collect::<Vec<_>>();

    if rows.is_empty() {
        rows = transcript_rows(cues);
        rows.truncate(8);
    }

    rows
}

fn result_meta(result: &SearchResult) -> String {
    let mut parts = Vec::new();
    if let Some(author) = &result.author {
        parts.push(author.clone());
    }
    if let Some(chapter_title) = &result.chapter_title {
        parts.push(format!("Chapter: {chapter_title}"));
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

#[derive(Debug, Clone, PartialEq, Eq)]
struct SnippetMatchParts {
    plain: String,
    before: String,
    match_text: String,
    after: String,
}

#[cfg(test)]
fn parse_snippet_match(snippet: &str) -> SnippetMatchParts {
    parse_snippet_match_for_terms(snippet, &[])
}

fn parse_snippet_match_for_terms(snippet: &str, preferred_terms: &[String]) -> SnippetMatchParts {
    let mut plain = String::new();
    let mut matches = Vec::new();
    let mut before = None;
    let mut trailing_after = "";
    let mut remaining = snippet;

    while let Some(start) = remaining.find("[[") {
        plain.push_str(&remaining[..start]);
        if before.is_none() {
            before = Some(plain.clone());
        }

        let marked_start = start + 2;
        let Some(end) = remaining[marked_start..].find("]]") else {
            plain.push_str(&remaining[start..]);
            remaining = "";
            break;
        };
        let marked_end = marked_start + end;
        let matched = &remaining[marked_start..marked_end];
        matches.push(clean_snippet(matched));
        plain.push_str(matched);
        remaining = &remaining[marked_end + 2..];
        trailing_after = remaining;
    }

    plain.push_str(remaining);
    let plain = normalize_snippet_fragment(&clean_snippet(snippet));
    if matches.is_empty() {
        return SnippetMatchParts {
            plain,
            before: String::new(),
            match_text: String::new(),
            after: String::new(),
        };
    }

    let preferred_matches = preferred_snippet_matches(&matches, preferred_terms);
    let matches = if preferred_matches.is_empty() {
        matches
    } else {
        preferred_matches
    };

    SnippetMatchParts {
        plain,
        before: normalize_snippet_fragment(&before.unwrap_or_default()),
        match_text: normalize_snippet_fragment(&matches.join(" · ")),
        after: normalize_snippet_fragment(&clean_snippet(trailing_after)),
    }
}

fn preferred_snippet_matches(matches: &[String], preferred_terms: &[String]) -> Vec<String> {
    if preferred_terms.is_empty() {
        return Vec::new();
    }
    let mut filtered = Vec::new();
    for preferred in preferred_terms {
        let preferred = preferred.to_ascii_lowercase();
        for matched in matches {
            let matched_lower = matched.to_ascii_lowercase();
            if (matched_lower.contains(preferred.as_str())
                || preferred.contains(matched_lower.as_str()))
                && !filtered.contains(matched)
            {
                filtered.push(matched.clone());
            }
        }
    }
    filtered
}

fn normalize_snippet_fragment(value: &str) -> String {
    value
        .split_whitespace()
        .map(str::trim)
        .filter(|part| !part.is_empty())
        .collect::<Vec<_>>()
        .join(" ")
}

fn youtube_embed_url(url: &str, timestamp: TimeMs) -> Option<String> {
    let video_id = youtube_video_id(url)?;
    Some(format!(
        "https://www.youtube-nocookie.com/embed/{video_id}?start={}&rel=0&playsinline=1&origin={YOUTUBE_EMBED_ORIGIN_ENCODED}",
        timestamp.seconds_floor().max(0)
    ))
}

fn youtube_video_id(url: &str) -> Option<String> {
    let lower = url.to_ascii_lowercase();
    if !(lower.contains("youtube.com")
        || lower.contains("youtube-nocookie.com")
        || lower.contains("youtu.be"))
    {
        return None;
    }

    if let Some(value) = query_param(url, "v").and_then(trim_youtube_id) {
        return Some(value.to_string());
    }

    for marker in ["youtu.be/", "/shorts/", "/embed/"] {
        if let Some(index) = lower.find(marker) {
            let start = index + marker.len();
            if let Some(value) = trim_youtube_id(&url[start..]) {
                return Some(value.to_string());
            }
        }
    }

    None
}

fn query_param<'a>(url: &'a str, key: &str) -> Option<&'a str> {
    let query_start = url.find('?')? + 1;
    let query_end = url[query_start..]
        .find('#')
        .map(|offset| query_start + offset)
        .unwrap_or(url.len());
    let query = &url[query_start..query_end];
    for part in query.split('&') {
        let (name, value) = part.split_once('=').unwrap_or((part, ""));
        if name == key {
            return Some(value);
        }
    }
    None
}

fn trim_youtube_id(value: &str) -> Option<&str> {
    let end = value.find(['?', '&', '#', '/', '=']).unwrap_or(value.len());
    let id = &value[..end];
    let valid = (6..=128).contains(&id.len())
        && id
            .chars()
            .all(|ch| ch.is_ascii_alphanumeric() || ch == '-' || ch == '_');
    valid.then_some(id)
}

fn slint_int(value: i64) -> i32 {
    value.clamp(i64::from(i32::MIN), i64::from(i32::MAX)) as i32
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
        return "No semantic profile configured for this database; using lexical retrieval."
            .to_string();
    }
    if status.retrieval_doc_count == 0 {
        return format!(
            "{} profiles, no retrieval docs built; using lexical retrieval.",
            status.profile_count
        );
    }
    if status.embedding_count == 0 {
        return format!(
            "{} profiles, {} docs, no embeddings built; using lexical retrieval.",
            status.profile_count, status.retrieval_doc_count
        );
    }
    if status.vector_index_count == 0 {
        return format!(
            "{} profiles, {} docs, {} embeddings, no vector index built; using lexical retrieval.",
            status.profile_count, status.retrieval_doc_count, status.embedding_count
        );
    }
    if status.index_stale == Some(true) {
        return "Semantic index is stale; Auto can use lexical retrieval until reindexed."
            .to_string();
    }
    format!(
        "{} profiles, {} docs, {} embeddings, {} vectors",
        status.profile_count,
        status.retrieval_doc_count,
        status.embedding_count,
        status.vector_index_count
    )
}

fn semantic_status_badge(status: &backend::SemanticStatusResponse) -> (&'static str, i32) {
    if !status.compiled {
        return ("Unavailable", 3);
    }
    if status.profile_count == 0
        || status.retrieval_doc_count == 0
        || status.embedding_count == 0
        || status.vector_index_count == 0
    {
        return ("Lexical", 2);
    }
    if status.index_stale == Some(true) {
        return ("Stale", 2);
    }
    ("Ready", 1)
}

fn semantic_action_label(status: &backend::SemanticStatusResponse) -> &'static str {
    if !status.compiled {
        return "";
    }
    if status.profile_count == 0 {
        return "Install";
    }
    if status.retrieval_doc_count == 0
        || status.embedding_count == 0
        || status.vector_index_count == 0
    {
        return "Index";
    }
    if status.index_stale == Some(true) {
        return "Update";
    }
    ""
}

fn speaker_source_summary(status: &fim_core::SpeakerDiagnostics) -> String {
    if status.speaker_turn_count > 0 || status.segment_speaker_summary_count > 0 {
        return format!(
            "{} speakers, {} aliases, {} turns, {} segment summaries",
            status.speaker_count,
            status.speaker_alias_count,
            status.speaker_turn_count,
            status.segment_speaker_summary_count
        );
    }
    if status.vtt_voice_tag_cue_count > 0 {
        return format!(
            "{} VTT voice-tag cues found; rebuild speaker/source evidence to create turns.",
            status.vtt_voice_tag_cue_count
        );
    }
    if status.media_speaker_hint_count > 0 || status.collection_speaker_hint_count > 0 {
        return format!(
            "{} speakers, {} aliases, {} media hints, {} collection hints",
            status.speaker_count,
            status.speaker_alias_count,
            status.media_speaker_hint_count,
            status.collection_speaker_hint_count
        );
    }
    if status.speaker_count > 0 || status.speaker_alias_count > 0 {
        return format!(
            "{} speakers, {} aliases, no turns indexed",
            status.speaker_count, status.speaker_alias_count
        );
    }
    "No speaker/source evidence indexed yet.".to_string()
}

fn speaker_source_status_badge(status: &fim_core::SpeakerDiagnostics) -> (&'static str, i32) {
    if status.speaker_turn_count > 0 || status.segment_speaker_summary_count > 0 {
        return ("Ready", 1);
    }
    if status.vtt_voice_tag_cue_count > 0 {
        return ("Rebuild", 2);
    }
    if status.speaker_count > 0
        || status.speaker_alias_count > 0
        || status.media_speaker_hint_count > 0
        || status.collection_speaker_hint_count > 0
    {
        return ("Hints", 2);
    }
    ("None", 0)
}

fn semantic_setup_summary(summary: &backend::SemanticSetupResponse) -> String {
    format!(
        "Semantic profile {} indexed: {} docs, {} embeddings written, {} skipped, {} failed, {} vectors",
        summary.profile_key,
        summary.docs_seen,
        summary.embeddings_written,
        summary.embeddings_skipped,
        summary.embeddings_failed,
        summary.vector_rows_indexed
    )
}

fn settings_display_path(path: &str) -> String {
    let Some(home) = std::env::var_os("HOME") else {
        return path.to_string();
    };
    if home.is_empty() {
        return path.to_string();
    }

    let home = std::path::PathBuf::from(home);
    let value = std::path::Path::new(path);
    let Ok(relative) = value.strip_prefix(&home) else {
        return path.to_string();
    };

    if relative.as_os_str().is_empty() {
        "~".to_string()
    } else {
        format!("~/{}", relative.display())
    }
}

fn local_llm_summary(status: &backend::LocalLlmStatusResponse) -> String {
    status.summary.clone()
}

fn local_llm_status_badge(status: &backend::LocalLlmStatusResponse) -> (&'static str, i32) {
    if !status.compiled {
        return ("Unavailable", 3);
    }
    if status.ready {
        return ("Ready", 1);
    }
    if status.provider == "Evidence-only" {
        return ("Fallback", 2);
    }
    if status.provider == "Ollama" && !status.running {
        return ("Setup", 2);
    }
    if status.provider == "Ollama" && !status.model_installed {
        return ("Install", 2);
    }
    ("Attention", 2)
}

fn short_hash(value: &str) -> String {
    value.chars().take(12).collect()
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

fn import_limit_from_ui(enabled: bool, value: i32) -> Option<usize> {
    enabled.then_some(value.max(1) as usize)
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

#[cfg(test)]
mod tests {
    use super::*;
    use fim_core::{MediaId, SegmentId, TrackId};

    #[test]
    fn disabled_import_limit_imports_full_playlist() {
        assert_eq!(import_limit_from_ui(false, 5), None);
    }

    #[test]
    fn enabled_import_limit_uses_clamped_limit() {
        assert_eq!(import_limit_from_ui(true, 5), Some(5));
        assert_eq!(import_limit_from_ui(true, 0), Some(1));
        assert_eq!(import_limit_from_ui(true, -20), Some(1));
    }

    #[test]
    fn import_progress_format_handles_indeterminate_and_counted_updates() {
        assert_eq!(
            format_import_progress(&backend::ImportProgress {
                label: "Reading YouTube collection".to_string(),
                completed: 0,
                total: 0,
            }),
            "Reading YouTube collection"
        );
        assert_eq!(
            format_import_progress(&backend::ImportProgress {
                label: "Importing YouTube videos".to_string(),
                completed: 37,
                total: 103,
            }),
            "Importing YouTube videos (37/103)"
        );
    }

    #[test]
    fn semantic_progress_fraction_handles_indeterminate_and_clamps() {
        fn progress(completed: usize, total: usize) -> backend::SemanticSetupProgress {
            backend::SemanticSetupProgress {
                label: "Embedding".to_string(),
                completed,
                total,
            }
        }

        assert_eq!(semantic_progress_fraction(&progress(0, 0)), 0.0);
        assert_eq!(semantic_progress_fraction(&progress(2, 8)), 0.25);
        assert_eq!(semantic_progress_fraction(&progress(12, 8)), 1.0);
    }

    #[test]
    fn semantic_progress_display_label_adds_percent_only_when_determinate() {
        fn progress(label: &str, completed: usize, total: usize) -> backend::SemanticSetupProgress {
            backend::SemanticSetupProgress {
                label: label.to_string(),
                completed,
                total,
            }
        }

        assert_eq!(
            semantic_progress_display_label(&progress("Loading semantic embedding model", 0, 0)),
            "Loading semantic embedding model"
        );
        assert_eq!(
            semantic_progress_display_label(&progress("Embedding docs 2/8", 2, 8)),
            "Embedding docs 2/8 (25%)"
        );
        assert_eq!(
            semantic_progress_display_label(&progress("Indexed vector rows", 12, 8)),
            "Indexed vector rows (100%)"
        );
    }

    #[test]
    fn settings_display_path_uses_home_shortcut_for_home_paths() {
        let Ok(home) = std::env::var("HOME") else {
            assert_eq!(
                settings_display_path("/var/tmp/findinmedia"),
                "/var/tmp/findinmedia"
            );
            return;
        };

        assert_eq!(settings_display_path(&home), "~");
        assert_eq!(
            settings_display_path(&format!("{home}/Library/Application Support/FindInMedia")),
            "~/Library/Application Support/FindInMedia"
        );
        assert_eq!(
            settings_display_path("/var/tmp/findinmedia"),
            "/var/tmp/findinmedia"
        );
    }

    #[test]
    fn local_llm_summary_distinguishes_readiness_states() {
        fn status(
            provider: &str,
            summary: &str,
            running: bool,
            model_installed: bool,
            ready: bool,
        ) -> backend::LocalLlmStatusResponse {
            backend::LocalLlmStatusResponse {
                compiled: true,
                trained: false,
                current: false,
                provider: provider.to_string(),
                model_key: Some("qwen3:4b-instruct".to_string()),
                model_options: vec!["qwen3:4b-instruct".to_string()],
                running,
                model_installed,
                ready,
                summary: summary.to_string(),
                diagnostic: None,
            }
        }

        assert_eq!(
            local_llm_summary(&status(
                "Ollama",
                "ready: Ollama · qwen3:4b-instruct",
                true,
                true,
                true,
            )),
            "ready: Ollama · qwen3:4b-instruct"
        );
        assert_eq!(
            local_llm_summary(&status(
                "Ollama",
                "needs model: qwen3:4b-instruct",
                true,
                false,
                false,
            )),
            "needs model: qwen3:4b-instruct"
        );
        assert_eq!(
            local_llm_summary(&backend::LocalLlmStatusResponse {
                compiled: false,
                trained: false,
                current: false,
                provider: "Evidence-only".to_string(),
                model_key: None,
                model_options: Vec::new(),
                running: false,
                model_installed: false,
                ready: true,
                summary: "fallback: evidence-only context".to_string(),
                diagnostic: Some("not compiled".to_string()),
            }),
            "fallback: evidence-only context"
        );
        assert_eq!(
            local_llm_status_badge(&status(
                "Ollama",
                "ready: Ollama · qwen3:4b-instruct",
                true,
                true,
                true,
            )),
            ("Ready", 1)
        );
        assert_eq!(
            local_llm_status_badge(&status(
                "Ollama",
                "needs model: qwen3:4b-instruct",
                true,
                false,
                false,
            )),
            ("Install", 2)
        );
        assert!(!local_llm_summary(&status(
            "Ollama",
            "ready: Ollama · qwen3:4b-instruct · library tuning metadata: findinmedia-library-mlx-lora · dataset abc123 · current library",
            true,
            true,
            true,
        ))
        .contains("8080"));
    }

    #[test]
    fn semantic_action_label_tracks_setup_state() {
        fn status(
            profile_count: usize,
            retrieval_doc_count: i64,
            embedding_count: i64,
            vector_index_count: i64,
            index_stale: Option<bool>,
        ) -> backend::SemanticStatusResponse {
            backend::SemanticStatusResponse {
                compiled: true,
                profile_count,
                embedding_model_count: profile_count,
                reranker_model_count: 0,
                retrieval_doc_count,
                embedding_count,
                vector_index_count,
                default_profile_exists: profile_count > 0,
                index_stale,
                current_embedding_model_key: None,
                current_embedding_provider: None,
                profiles: Vec::new(),
            }
        }

        assert_eq!(semantic_action_label(&status(0, 0, 0, 0, None)), "Install");
        assert_eq!(semantic_action_label(&status(1, 0, 0, 0, None)), "Index");
        assert_eq!(
            semantic_action_label(&status(1, 2, 2, 2, Some(true))),
            "Update"
        );
        assert_eq!(semantic_action_label(&status(1, 2, 2, 2, Some(false))), "");
    }

    #[test]
    fn youtube_embed_url_extracts_supported_url_shapes() {
        assert_eq!(
            youtube_embed_url(
                "https://www.youtube.com/watch?v=k-meLQaYP5Y",
                TimeMs(12_345)
            )
            .as_deref(),
            Some("https://www.youtube-nocookie.com/embed/k-meLQaYP5Y?start=12&rel=0&playsinline=1&origin=https%3A%2F%2Fcom.findinmedia.findinmedia")
        );
        assert_eq!(
            youtube_embed_url("https://youtu.be/k-meLQaYP5Y?si=abc", TimeMs(42_000)).as_deref(),
            Some("https://www.youtube-nocookie.com/embed/k-meLQaYP5Y?start=42&rel=0&playsinline=1&origin=https%3A%2F%2Fcom.findinmedia.findinmedia")
        );
        assert_eq!(
            youtube_embed_url(
                "https://www.youtube.com/shorts/k-meLQaYP5Y?feature=share",
                TimeMs(0)
            )
            .as_deref(),
            Some("https://www.youtube-nocookie.com/embed/k-meLQaYP5Y?start=0&rel=0&playsinline=1&origin=https%3A%2F%2Fcom.findinmedia.findinmedia")
        );
        assert_eq!(
            youtube_embed_url(
                "https://www.youtube-nocookie.com/embed/k-meLQaYP5Y",
                TimeMs(1_000)
            )
            .as_deref(),
            Some("https://www.youtube-nocookie.com/embed/k-meLQaYP5Y?start=1&rel=0&playsinline=1&origin=https%3A%2F%2Fcom.findinmedia.findinmedia")
        );
    }

    #[test]
    fn youtube_embed_url_rejects_invalid_urls() {
        assert!(youtube_embed_url("https://example.com/watch?v=k-meLQaYP5Y", TimeMs(0)).is_none());
        assert!(youtube_embed_url("https://www.youtube.com/watch?v=bad!", TimeMs(0)).is_none());
        assert!(youtube_embed_url("https://www.youtube.com/watch", TimeMs(0)).is_none());
    }

    #[test]
    fn youtube_embed_url_uses_result_timestamp_for_timestamped_urls() {
        assert_eq!(
            youtube_embed_url("https://youtu.be/k-meLQaYP5Y?t=99", TimeMs(42_500)).as_deref(),
            Some("https://www.youtube-nocookie.com/embed/k-meLQaYP5Y?start=42&rel=0&playsinline=1&origin=https%3A%2F%2Fcom.findinmedia.findinmedia")
        );
    }

    #[test]
    fn parse_snippet_match_handles_no_match() {
        assert_eq!(
            parse_snippet_match("hello there"),
            SnippetMatchParts {
                plain: "hello there".to_string(),
                before: String::new(),
                match_text: String::new(),
                after: String::new(),
            }
        );
    }

    #[test]
    fn parse_snippet_match_handles_one_match() {
        assert_eq!(
            parse_snippet_match("it was [[scott]] meyers"),
            SnippetMatchParts {
                plain: "it was scott meyers".to_string(),
                before: "it was".to_string(),
                match_text: "scott".to_string(),
                after: "meyers".to_string(),
            }
        );
    }

    #[test]
    fn parse_snippet_match_handles_multiple_matches() {
        assert_eq!(
            parse_snippet_match("[[scott]] said [[meyers]] again"),
            SnippetMatchParts {
                plain: "scott said meyers again".to_string(),
                before: String::new(),
                match_text: "scott · meyers".to_string(),
                after: "again".to_string(),
            }
        );
    }

    #[test]
    fn parse_snippet_match_prefers_backend_matched_terms() {
        assert_eq!(
            parse_snippet_match_for_terms(
                "[[alex]] asks [[bjarne]] about language design",
                &["bjarne".to_string()]
            ),
            SnippetMatchParts {
                plain: "alex asks bjarne about language design".to_string(),
                before: String::new(),
                match_text: "bjarne".to_string(),
                after: "about language design".to_string(),
            }
        );
    }

    #[test]
    fn video_host_visibility_requires_full_viewport_containment() {
        let viewport = FloatRect::new(14.0, 278.0, 1848.0, 910.0);
        assert!(rect_fully_contains(
            FloatRect::new(30.0, 410.0, 220.0, 124.0),
            viewport
        ));
        assert!(!rect_fully_contains(
            FloatRect::new(30.0, 250.0, 220.0, 124.0),
            viewport
        ));
        assert!(!rect_fully_contains(
            FloatRect::new(30.0, 1100.0, 220.0, 124.0),
            viewport
        ));
        assert!(!rect_fully_contains(
            FloatRect::new(30.0, 410.0, 0.0, 124.0),
            viewport
        ));
        assert!(!rect_fully_contains(
            FloatRect::new(30.0, f32::NAN, 220.0, 124.0),
            viewport
        ));
    }

    #[test]
    fn result_open_timestamp_uses_configured_context_without_crossing_boundary() {
        let result = SearchResult {
            segment_id: SegmentId(52),
            media_id: MediaId(1),
            track_id: TrackId(1),
            title: "Programming Conversations Lecture 1 Part 1".to_string(),
            author: None,
            start_ms: TimeMs(1_911_720),
            end_ms: TimeMs(1_913_870),
            context_start_ms: TimeMs(1_894_230),
            timestamp: "31:51".to_string(),
            snippet: "[[meeps]]".to_string(),
            score: -10.49,
            source_url: Some("https://www.youtube.com/watch?v=k-meLQaYP5Y".to_string()),
            open_url: Some("https://www.youtube.com/watch?v=k-meLQaYP5Y&t=1911s".to_string()),
            chapter_title: None,
            chapter_start_ms: None,
            chapter_open_url: None,
            collection_titles: Vec::new(),
            scores: None,
            matched_terms: Vec::new(),
            semantic_profile: None,
            collapsed_segment_ids: Vec::new(),
        };

        assert_eq!(result_open_timestamp(&result, 3), TimeMs(1_908_720));
        assert_eq!(
            result_open_url(&result, 3),
            "https://www.youtube.com/watch?v=k-meLQaYP5Y&t=1908s"
        );
        assert_eq!(result_open_timestamp(&result, 30), TimeMs(1_894_230));
    }

    #[test]
    fn citation_open_timestamp_uses_configured_context_without_crossing_boundary() {
        let citation = backend::LibraryAnswerCitation {
            evidence_id: "E1".to_string(),
            segment_id: 52,
            media_id: 1,
            title: "Programming Conversations Lecture 1 Part 1".to_string(),
            timestamp: "31:51".to_string(),
            start_ms: 1_911_720,
            end_ms: 1_913_870,
            context_start_ms: 1_894_230,
            open_url: Some("https://www.youtube.com/watch?v=k-meLQaYP5Y&t=1911s".to_string()),
        };

        assert_eq!(citation_open_timestamp(&citation, 3), TimeMs(1_908_720));
        assert_eq!(
            citation_open_url(&citation, 3),
            "https://www.youtube.com/watch?v=k-meLQaYP5Y&t=1908s"
        );
        assert_eq!(citation_open_timestamp(&citation, 30), TimeMs(1_894_230));
    }

    fn answer_response(answer: &str) -> backend::LibraryAskResponse {
        answer_response_with_sections(answer, Vec::new())
    }

    fn answer_response_with_sections(
        answer: &str,
        answer_sections: Vec<backend::LibraryAnswerSection>,
    ) -> backend::LibraryAskResponse {
        backend::LibraryAskResponse {
            answer: answer.to_string(),
            answer_sections,
            model_key: "test-model".to_string(),
            weak_evidence: false,
            citations: vec![answer_citation("E1", 52), answer_citation("E2", 53)],
            evidence: vec![
                answer_evidence("E1", 52, "one [[selected]] parent"),
                answer_evidence("E2", 53, "two [[selected]] parent"),
            ],
            citation_summary: String::new(),
            search_warnings: Vec::new(),
            degraded: false,
            session_id: None,
        }
    }

    fn answer_section(text: &str, evidence_ids: &[&str]) -> backend::LibraryAnswerSection {
        backend::LibraryAnswerSection {
            text: text.to_string(),
            evidence_ids: evidence_ids.iter().map(|id| id.to_string()).collect(),
        }
    }

    fn answer_citation(evidence_id: &str, segment_id: i64) -> backend::LibraryAnswerCitation {
        backend::LibraryAnswerCitation {
            evidence_id: evidence_id.to_string(),
            segment_id,
            media_id: 1,
            title: format!("Lecture {segment_id}"),
            timestamp: "02:30".to_string(),
            start_ms: 150_000,
            end_ms: 153_000,
            context_start_ms: 120_000,
            open_url: Some("https://www.youtube.com/watch?v=k-meLQaYP5Y&t=150s".to_string()),
        }
    }

    fn answer_evidence(
        evidence_id: &str,
        segment_id: i64,
        snippet: &str,
    ) -> backend::LibraryAnswerEvidence {
        backend::LibraryAnswerEvidence {
            evidence_id: evidence_id.to_string(),
            segment_id,
            media_id: 1,
            title: format!("Lecture {segment_id}"),
            timestamp: "02:30".to_string(),
            start_ms: 150_000,
            end_ms: 153_000,
            open_url: Some("https://www.youtube.com/watch?v=k-meLQaYP5Y&t=150s".to_string()),
            snippet: snippet.to_string(),
        }
    }

    #[test]
    fn answer_detail_rows_interleave_cited_evidence_after_paragraphs() {
        let rows = answer_detail_rows(
            &answer_response_with_sections(
                "Flat compatibility answer should not drive detailed placement.",
                vec![
                    answer_section("First cited paragraph.", &["E1"]),
                    answer_section("Second cited paragraph.", &["E2"]),
                ],
            ),
            3,
        );

        assert_eq!(rows.len(), 4);
        assert_eq!(rows[0].kind, 0);
        assert_eq!(rows[0].evidence_id, SharedString::from("E1"));
        assert_eq!(rows[0].text, SharedString::from("First cited paragraph."));
        assert_eq!(rows[1].kind, 1);
        assert_eq!(rows[1].evidence_id, SharedString::from("E1"));
        assert_eq!(rows[1].citation_index, 0);
        assert_eq!(rows[2].kind, 0);
        assert_eq!(rows[2].evidence_id, SharedString::from("E2"));
        assert_eq!(rows[2].text, SharedString::from("Second cited paragraph."));
        assert_eq!(rows[3].kind, 1);
        assert_eq!(rows[3].evidence_id, SharedString::from("E2"));
        assert_eq!(rows[3].citation_index, 1);
    }

    #[test]
    fn answer_detail_rows_do_not_split_flat_answer_when_sections_exist() {
        let rows = answer_detail_rows(
            &answer_response_with_sections(
                "At 02:34, [E1] mentions Sean Parent. At 00:17, [E2] mentions Alex.",
                vec![
                    answer_section("At 02:34, this clip mentions Sean Parent.", &["E1"]),
                    answer_section("At 00:17, this clip mentions Alex.", &["E2"]),
                ],
            ),
            3,
        );

        assert_eq!(rows.len(), 4);
        assert_eq!(rows[0].kind, 0);
        assert_eq!(
            rows[0].text,
            SharedString::from("At 02:34, this clip mentions Sean Parent.")
        );
        assert_eq!(rows[1].kind, 1);
        assert_eq!(rows[1].evidence_id, SharedString::from("E1"));
        assert_eq!(rows[2].kind, 0);
        assert_eq!(
            rows[2].text,
            SharedString::from("At 00:17, this clip mentions Alex.")
        );
        assert_eq!(rows[3].kind, 1);
        assert_eq!(rows[3].evidence_id, SharedString::from("E2"));
    }

    #[test]
    fn answer_detail_rows_append_evidence_when_answer_has_no_markers() {
        let rows = answer_detail_rows(&answer_response("Answer without evidence markers."), 3);

        assert_eq!(rows.len(), 3);
        assert_eq!(rows[0].kind, 0);
        assert_eq!(rows[1].evidence_id, SharedString::from("E1"));
        assert_eq!(rows[2].evidence_id, SharedString::from("E2"));
    }

    #[test]
    fn answer_detail_rows_do_not_duplicate_repeated_markers() {
        let rows = answer_detail_rows(
            &answer_response_with_sections(
                "Repeated flat answer.",
                vec![
                    answer_section("First E1 section.", &["E1"]),
                    answer_section("Second E1 section.", &["E1"]),
                ],
            ),
            3,
        );
        let e1_count = rows
            .iter()
            .filter(|row| row.kind == 1 && row.evidence_id == "E1")
            .count();

        assert_eq!(e1_count, 1);
        assert_eq!(rows[1].citation_index, 0);
    }

    #[test]
    fn answer_detail_rows_append_known_evidence_after_missing_marker() {
        let rows = answer_detail_rows(
            &answer_response_with_sections(
                "The model cited a missing marker.",
                vec![answer_section("The model cited a missing marker.", &["E9"])],
            ),
            3,
        );

        assert_eq!(rows.len(), 3);
        assert_eq!(rows[0].evidence_id, SharedString::new());
        assert_eq!(rows[1].evidence_id, SharedString::from("E1"));
        assert_eq!(rows[2].evidence_id, SharedString::from("E2"));
    }

    #[test]
    fn answer_detail_rows_strip_hit_markup_and_build_embed_url() {
        let rows = answer_detail_rows(
            &answer_response_with_sections("Cited.", vec![answer_section("Cited.", &["E1"])]),
            3,
        );
        let evidence = rows
            .iter()
            .find(|row| row.kind == 1 && row.evidence_id == "E1")
            .unwrap();

        assert_eq!(evidence.text, SharedString::from("one selected parent"));
        assert!(evidence.has_embed);
        assert_eq!(
            evidence.embed_url,
            SharedString::from(
                "https://www.youtube-nocookie.com/embed/k-meLQaYP5Y?start=147&rel=0&playsinline=1&origin=https%3A%2F%2Fcom.findinmedia.findinmedia"
            )
        );
    }

    #[test]
    fn result_rows_keep_precise_open_url_separate_from_chapter_url() {
        let result = SearchResult {
            segment_id: SegmentId(21),
            media_id: MediaId(1),
            track_id: TrackId(1),
            title: "Programming Conversations Lecture 1 Part 1".to_string(),
            author: Some("A9 Videos".to_string()),
            start_ms: TimeMs(725_839),
            end_ms: TimeMs(727_750),
            context_start_ms: TimeMs(700_030),
            timestamp: "12:05".to_string(),
            snippet: "you mean [[scott]] m no".to_string(),
            score: -6.02,
            source_url: Some("https://www.youtube.com/watch?v=k-meLQaYP5Y".to_string()),
            open_url: Some("https://www.youtube.com/watch?v=k-meLQaYP5Y&t=725s".to_string()),
            chapter_title: Some("Who is a programmer".to_string()),
            chapter_start_ms: Some(TimeMs(470_000)),
            chapter_open_url: Some(
                "https://www.youtube.com/watch?v=k-meLQaYP5Y&t=470s".to_string(),
            ),
            collection_titles: Vec::new(),
            scores: None,
            matched_terms: Vec::new(),
            semantic_profile: None,
            collapsed_segment_ids: Vec::new(),
        };

        let rows = result_rows(&[result], 3);

        assert_eq!(rows.len(), 1);
        assert_eq!(
            rows[0].url,
            SharedString::from("https://www.youtube.com/watch?v=k-meLQaYP5Y&t=722s")
        );
        assert_eq!(rows[0].index, 0);
        assert_eq!(rows[0].start_ms, 725_839);
        assert_eq!(rows[0].end_ms, 727_750);
        assert_eq!(
            rows[0].snippet_plain,
            SharedString::from("you mean scott m no")
        );
        assert_eq!(rows[0].snippet_match, SharedString::from("scott"));
        assert!(rows[0].has_embed);
        assert_eq!(
            rows[0].embed_url,
            SharedString::from(
                "https://www.youtube-nocookie.com/embed/k-meLQaYP5Y?start=722&rel=0&playsinline=1&origin=https%3A%2F%2Fcom.findinmedia.findinmedia"
            )
        );
        assert_eq!(
            rows[0].chapter_title,
            SharedString::from("Who is a programmer")
        );
        assert_eq!(rows[0].chapter_timestamp, SharedString::from("07:50"));
        assert_eq!(
            rows[0].chapter_url,
            SharedString::from("https://www.youtube.com/watch?v=k-meLQaYP5Y&t=470s")
        );
    }

    #[test]
    fn result_rows_leave_local_and_manual_rows_without_embed() {
        let result = SearchResult {
            segment_id: SegmentId(22),
            media_id: MediaId(2),
            track_id: TrackId(2),
            title: "Local talk".to_string(),
            author: None,
            start_ms: TimeMs(5_000),
            end_ms: TimeMs(7_000),
            context_start_ms: TimeMs(0),
            timestamp: "00:05".to_string(),
            snippet: "local [[caption]] hit".to_string(),
            score: -1.0,
            source_url: Some("file:///tmp/local.mp4".to_string()),
            open_url: None,
            chapter_title: None,
            chapter_start_ms: None,
            chapter_open_url: None,
            collection_titles: Vec::new(),
            scores: None,
            matched_terms: Vec::new(),
            semantic_profile: None,
            collapsed_segment_ids: Vec::new(),
        };

        let rows = result_rows(&[result], 3);

        assert_eq!(rows.len(), 1);
        assert_eq!(
            rows[0].snippet_plain,
            SharedString::from("local caption hit")
        );
        assert_eq!(rows[0].snippet_match, SharedString::from("caption"));
        assert!(!rows[0].has_embed);
        assert_eq!(rows[0].embed_url, SharedString::new());
    }
}
