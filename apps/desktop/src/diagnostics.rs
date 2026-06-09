use directories::ProjectDirs;
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;
use std::fs::{self, OpenOptions};
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::{mpsc, Arc, Mutex, Once, OnceLock};
use std::thread::{self, JoinHandle};
use std::time::{Duration, SystemTime, UNIX_EPOCH};

pub type DiagnosticFields = BTreeMap<String, DiagnosticLogFieldValue>;

const DEFAULT_MAX_TOTAL_BYTES: u64 = 50 * 1024 * 1024;
const DEFAULT_MAX_FILE_BYTES: u64 = 5 * 1024 * 1024;
const DEFAULT_MAX_AGE: Duration = Duration::from_secs(60 * 60 * 24 * 30);
const MAX_PENDING_EVENTS: usize = 4_096;
const MAX_STRING_LENGTH: usize = 4_096;
const REDUCED_MAX_STRING_LENGTH: usize = 1_024;
const MAX_ARRAY_VALUES: usize = 50;
const REDUCED_MAX_ARRAY_VALUES: usize = 10;
const MAX_LINE_BYTES: usize = 64 * 1024;
const LOG_FILE_PREFIX: &str = "diagnostic-log-";
const LOG_FILE_EXTENSION: &str = "jsonl";

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum DiagnosticLogLevel {
    Debug,
    Diagnostic,
    Info,
    Warning,
    Error,
}

impl DiagnosticLogLevel {
    fn priority(self) -> u8 {
        match self {
            Self::Debug => 0,
            Self::Diagnostic => 1,
            Self::Info => 2,
            Self::Warning => 3,
            Self::Error => 4,
        }
    }

    fn is_recorded(self, minimum_level: Self) -> bool {
        matches!(self, Self::Warning | Self::Error) || self.priority() >= minimum_level.priority()
    }

    fn can_drop_under_backpressure(self) -> bool {
        matches!(self, Self::Debug | Self::Diagnostic | Self::Info)
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub enum DiagnosticLogFieldPrivacy {
    Public,
    Path,
    Query,
    Private,
    Error,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "camelCase")]
pub enum DiagnosticLogFieldStorage {
    String {
        value: String,
        #[serde(skip_serializing_if = "is_false")]
        truncated: bool,
        #[serde(rename = "originalLength", skip_serializing_if = "Option::is_none")]
        original_length: Option<usize>,
    },
    StringArray {
        value: Vec<String>,
        count: usize,
        #[serde(skip_serializing_if = "is_false")]
        truncated: bool,
    },
    Integer {
        value: i64,
    },
    UnsignedInteger {
        value: u64,
    },
    Double {
        value: f64,
    },
    Boolean {
        value: bool,
    },
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct DiagnosticLogFieldValue {
    pub privacy: DiagnosticLogFieldPrivacy,
    #[serde(flatten)]
    pub storage: DiagnosticLogFieldStorage,
}

impl DiagnosticLogFieldValue {
    pub fn public_string(value: impl Into<String>) -> Self {
        Self::string(DiagnosticLogFieldPrivacy::Public, value)
    }

    pub fn public_string_array(values: impl IntoIterator<Item = impl Into<String>>) -> Self {
        let values = values.into_iter().map(Into::into).collect::<Vec<_>>();
        Self {
            privacy: DiagnosticLogFieldPrivacy::Public,
            storage: DiagnosticLogFieldStorage::StringArray {
                count: values.len(),
                value: values,
                truncated: false,
            },
        }
    }

    pub fn public_i64(value: i64) -> Self {
        Self {
            privacy: DiagnosticLogFieldPrivacy::Public,
            storage: DiagnosticLogFieldStorage::Integer { value },
        }
    }

    pub fn public_u64(value: u64) -> Self {
        Self {
            privacy: DiagnosticLogFieldPrivacy::Public,
            storage: DiagnosticLogFieldStorage::UnsignedInteger { value },
        }
    }

    pub fn public_usize(value: usize) -> Self {
        Self::public_u64(value as u64)
    }

    pub fn public_bool(value: bool) -> Self {
        Self {
            privacy: DiagnosticLogFieldPrivacy::Public,
            storage: DiagnosticLogFieldStorage::Boolean { value },
        }
    }

    pub fn path(value: impl Into<String>) -> Self {
        Self::string(DiagnosticLogFieldPrivacy::Path, value)
    }

    pub fn query(value: impl Into<String>) -> Self {
        Self::string(DiagnosticLogFieldPrivacy::Query, value)
    }

    pub fn private(value: impl Into<String>) -> Self {
        Self::string(DiagnosticLogFieldPrivacy::Private, value)
    }

    pub fn error(value: impl Into<String>) -> Self {
        Self::string(DiagnosticLogFieldPrivacy::Error, value)
    }

    fn string(privacy: DiagnosticLogFieldPrivacy, value: impl Into<String>) -> Self {
        Self {
            privacy,
            storage: DiagnosticLogFieldStorage::String {
                value: value.into(),
                truncated: false,
                original_length: None,
            },
        }
    }

    fn capped(&self, max_string_length: usize, max_array_values: usize) -> Self {
        match &self.storage {
            DiagnosticLogFieldStorage::String { value, .. } => {
                let length = value.chars().count();
                if length <= max_string_length {
                    return self.clone();
                }
                Self {
                    privacy: self.privacy,
                    storage: DiagnosticLogFieldStorage::String {
                        value: value.chars().take(max_string_length).collect(),
                        truncated: true,
                        original_length: Some(length),
                    },
                }
            }
            DiagnosticLogFieldStorage::StringArray { value, count, .. } => {
                let mut did_truncate_strings = false;
                let values = value
                    .iter()
                    .take(max_array_values)
                    .map(|item| {
                        let length = item.chars().count();
                        if length > max_string_length {
                            did_truncate_strings = true;
                            item.chars().take(max_string_length).collect()
                        } else {
                            item.clone()
                        }
                    })
                    .collect::<Vec<_>>();
                Self {
                    privacy: self.privacy,
                    storage: DiagnosticLogFieldStorage::StringArray {
                        count: (*count).max(value.len()),
                        truncated: value.len() > max_array_values || did_truncate_strings,
                        value: values,
                    },
                }
            }
            DiagnosticLogFieldStorage::Integer { .. }
            | DiagnosticLogFieldStorage::UnsignedInteger { .. }
            | DiagnosticLogFieldStorage::Double { .. }
            | DiagnosticLogFieldStorage::Boolean { .. } => self.clone(),
        }
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct DiagnosticLogEvent {
    #[serde(rename = "schemaVersion")]
    pub schema_version: u8,
    #[serde(rename = "timestampUnixMillis")]
    pub timestamp_unix_millis: u64,
    pub level: DiagnosticLogLevel,
    pub category: String,
    pub event: String,
    #[serde(rename = "processId")]
    pub process_id: u32,
    #[serde(rename = "threadId")]
    pub thread_id: String,
    #[serde(rename = "threadName", skip_serializing_if = "Option::is_none")]
    pub thread_name: Option<String>,
    pub fields: DiagnosticFields,
}

impl DiagnosticLogEvent {
    pub fn new(
        level: DiagnosticLogLevel,
        category: &str,
        event: &str,
        fields: DiagnosticFields,
    ) -> Self {
        let current_thread = thread::current();
        Self {
            schema_version: 1,
            timestamp_unix_millis: now_unix_millis(),
            level,
            category: category.to_string(),
            event: event.to_string(),
            process_id: std::process::id(),
            thread_id: format!("{:?}", current_thread.id()),
            thread_name: current_thread.name().map(ToOwned::to_owned),
            fields,
        }
    }

    fn capped(&self, max_string_length: usize, max_array_values: usize) -> Self {
        Self {
            schema_version: self.schema_version,
            timestamp_unix_millis: self.timestamp_unix_millis,
            level: self.level,
            category: self.category.clone(),
            event: self.event.clone(),
            process_id: self.process_id,
            thread_id: self.thread_id.clone(),
            thread_name: self.thread_name.clone(),
            fields: self
                .fields
                .iter()
                .map(|(key, value)| {
                    (
                        key.clone(),
                        value.capped(max_string_length, max_array_values),
                    )
                })
                .collect(),
        }
    }
}

#[derive(Debug, Clone)]
pub struct DiagnosticLoggerConfig {
    pub directory: PathBuf,
    pub max_total_bytes: u64,
    pub max_file_bytes: u64,
    pub max_age: Duration,
}

impl DiagnosticLoggerConfig {
    pub fn new(directory: PathBuf) -> Self {
        Self {
            directory,
            max_total_bytes: DEFAULT_MAX_TOTAL_BYTES,
            max_file_bytes: DEFAULT_MAX_FILE_BYTES,
            max_age: DEFAULT_MAX_AGE,
        }
    }
}

pub struct DiagnosticLogger {
    inner: Mutex<LoggerInner>,
    pending_events: Arc<AtomicUsize>,
    dropped_low_severity_events: Arc<AtomicU64>,
}

struct LoggerInner {
    sender: Option<mpsc::Sender<LogCommand>>,
    worker: Option<JoinHandle<()>>,
    minimum_level: DiagnosticLogLevel,
    directory: Option<PathBuf>,
}

enum LogCommand {
    Event(DiagnosticLogEvent),
    Flush(mpsc::Sender<()>),
    #[cfg(test)]
    LogFiles(mpsc::Sender<Vec<PathBuf>>),
    Shutdown,
}

struct WorkerState {
    config: DiagnosticLoggerConfig,
    pending_events: Arc<AtomicUsize>,
    dropped_low_severity_events: Arc<AtomicU64>,
    current_log_file: Option<PathBuf>,
    current_log_file_bytes: u64,
    file_sequence: u64,
}

impl DiagnosticLogger {
    pub fn new() -> Self {
        Self {
            inner: Mutex::new(LoggerInner {
                sender: None,
                worker: None,
                minimum_level: DiagnosticLogLevel::Info,
                directory: None,
            }),
            pending_events: Arc::new(AtomicUsize::new(0)),
            dropped_low_severity_events: Arc::new(AtomicU64::new(0)),
        }
    }

    pub fn configure(&self, config: DiagnosticLoggerConfig) {
        self.shutdown_worker();
        let (sender, receiver) = mpsc::channel();
        let directory = config.directory.clone();
        let pending_events = self.pending_events.clone();
        let dropped_low_severity_events = self.dropped_low_severity_events.clone();
        let worker = thread::Builder::new()
            .name("findinmedia-diagnostic-log".to_string())
            .spawn(move || {
                WorkerState::new(config, pending_events, dropped_low_severity_events).run(receiver);
            });

        if let Ok(worker) = worker {
            let mut inner = self.inner.lock().unwrap();
            inner.sender = Some(sender);
            inner.worker = Some(worker);
            inner.directory = Some(directory);
        }
    }

    #[allow(dead_code)]
    pub fn set_minimum_level(&self, minimum_level: DiagnosticLogLevel) {
        self.inner.lock().unwrap().minimum_level = minimum_level;
    }

    pub fn log(
        &self,
        level: DiagnosticLogLevel,
        category: &str,
        event: &str,
        fields: DiagnosticFields,
    ) {
        let (sender, minimum_level) = {
            let inner = self.inner.lock().unwrap();
            (inner.sender.clone(), inner.minimum_level)
        };
        let Some(sender) = sender else {
            return;
        };
        if !level.is_recorded(minimum_level) {
            return;
        }
        if self.pending_events.load(Ordering::Relaxed) >= MAX_PENDING_EVENTS
            && level.can_drop_under_backpressure()
        {
            self.dropped_low_severity_events
                .fetch_add(1, Ordering::Relaxed);
            return;
        }
        self.pending_events.fetch_add(1, Ordering::Relaxed);
        let log_event = DiagnosticLogEvent::new(level, category, event, fields);
        if sender.send(LogCommand::Event(log_event)).is_err() {
            self.pending_events.fetch_sub(1, Ordering::Relaxed);
        }
    }

    pub fn flush(&self) {
        let sender = self.inner.lock().unwrap().sender.clone();
        let Some(sender) = sender else {
            return;
        };
        let (complete_sender, complete_receiver) = mpsc::channel();
        if sender.send(LogCommand::Flush(complete_sender)).is_ok() {
            let _ = complete_receiver.recv_timeout(Duration::from_secs(2));
        }
    }

    #[cfg(test)]
    pub fn current_log_file_paths(&self) -> Vec<PathBuf> {
        self.flush();
        let sender = self.inner.lock().unwrap().sender.clone();
        let Some(sender) = sender else {
            return Vec::new();
        };
        let (paths_sender, paths_receiver) = mpsc::channel();
        if sender.send(LogCommand::LogFiles(paths_sender)).is_err() {
            return Vec::new();
        }
        paths_receiver
            .recv_timeout(Duration::from_secs(2))
            .unwrap_or_default()
    }

    fn shutdown_worker(&self) {
        let worker = {
            let mut inner = self.inner.lock().unwrap();
            if let Some(sender) = inner.sender.take() {
                let _ = sender.send(LogCommand::Shutdown);
            }
            inner.directory = None;
            inner.worker.take()
        };
        if let Some(worker) = worker {
            let _ = worker.join();
        }
        self.pending_events.store(0, Ordering::Relaxed);
        self.dropped_low_severity_events.store(0, Ordering::Relaxed);
    }
}

impl Default for DiagnosticLogger {
    fn default() -> Self {
        Self::new()
    }
}

impl Drop for DiagnosticLogger {
    fn drop(&mut self) {
        self.shutdown_worker();
    }
}

impl WorkerState {
    fn new(
        config: DiagnosticLoggerConfig,
        pending_events: Arc<AtomicUsize>,
        dropped_low_severity_events: Arc<AtomicU64>,
    ) -> Self {
        Self {
            config,
            pending_events,
            dropped_low_severity_events,
            current_log_file: None,
            current_log_file_bytes: 0,
            file_sequence: 0,
        }
    }

    fn run(mut self, receiver: mpsc::Receiver<LogCommand>) {
        self.prepare_directory();
        self.prune_logs();
        while let Ok(command) = receiver.recv() {
            match command {
                LogCommand::Event(event) => {
                    self.pending_events.fetch_sub(1, Ordering::Relaxed);
                    if let Some(summary) = self.take_dropped_summary() {
                        self.write_event(&summary);
                    }
                    self.write_event(&event);
                }
                LogCommand::Flush(reply) => {
                    let _ = reply.send(());
                }
                #[cfg(test)]
                LogCommand::LogFiles(reply) => {
                    let _ = reply.send(
                        self.log_file_records()
                            .into_iter()
                            .map(|record| record.path)
                            .collect(),
                    );
                }
                LogCommand::Shutdown => break,
            }
        }
    }

    fn write_event(&mut self, event: &DiagnosticLogEvent) {
        let Some(line) = encoded_line(event) else {
            return;
        };
        let file = match self.writable_log_file(line.len() as u64) {
            Ok(file) => file,
            Err(_) => return,
        };
        if append_line(&file, &line).is_ok() {
            self.current_log_file_bytes = self
                .current_log_file_bytes
                .saturating_add(line.len() as u64);
            self.prune_logs();
        }
    }

    fn writable_log_file(&mut self, additional_bytes: u64) -> io::Result<PathBuf> {
        if let Some(file) = self.current_log_file.as_ref() {
            if file.exists()
                && self.current_log_file_bytes > 0
                && self.current_log_file_bytes.saturating_add(additional_bytes)
                    <= self.config.max_file_bytes
            {
                return Ok(file.clone());
            }
        }

        self.file_sequence = self.file_sequence.saturating_add(1);
        let file = self.config.directory.join(format!(
            "{LOG_FILE_PREFIX}{}-{}-{}.{}",
            now_unix_millis(),
            std::process::id(),
            self.file_sequence,
            LOG_FILE_EXTENSION
        ));
        if !file.exists() {
            OpenOptions::new()
                .create_new(true)
                .write(true)
                .open(&file)?;
            set_private_file_permissions(&file);
        }
        self.current_log_file_bytes = file.metadata().map(|metadata| metadata.len()).unwrap_or(0);
        self.current_log_file = Some(file.clone());
        Ok(file)
    }

    fn take_dropped_summary(&self) -> Option<DiagnosticLogEvent> {
        let dropped = self.dropped_low_severity_events.swap(0, Ordering::Relaxed);
        (dropped > 0).then(|| {
            DiagnosticLogEvent::new(
                DiagnosticLogLevel::Warning,
                "diagnosticLog",
                "diagnosticLog.droppedEvents",
                fields([(
                    "droppedLowSeverityEvents",
                    DiagnosticLogFieldValue::public_u64(dropped),
                )]),
            )
        })
    }

    fn prepare_directory(&self) {
        if fs::create_dir_all(&self.config.directory).is_ok() {
            set_private_directory_permissions(&self.config.directory);
        }
    }

    fn prune_logs(&mut self) {
        let now = SystemTime::now();
        for record in self.log_file_records() {
            if now.duration_since(record.modified_at).unwrap_or_default() > self.config.max_age {
                let _ = fs::remove_file(&record.path);
                if self.current_log_file.as_ref() == Some(&record.path) {
                    self.current_log_file = None;
                    self.current_log_file_bytes = 0;
                }
            }
        }

        let mut records = self.log_file_records();
        let mut total_bytes = records.iter().map(|record| record.bytes).sum::<u64>();
        for record in records.drain(..) {
            if total_bytes <= self.config.max_total_bytes {
                break;
            }
            let _ = fs::remove_file(&record.path);
            total_bytes = total_bytes.saturating_sub(record.bytes);
            if self.current_log_file.as_ref() == Some(&record.path) {
                self.current_log_file = None;
                self.current_log_file_bytes = 0;
            }
        }
    }

    fn log_file_records(&self) -> Vec<LogFileRecord> {
        let mut records = fs::read_dir(&self.config.directory)
            .ok()
            .into_iter()
            .flatten()
            .filter_map(|entry| {
                let entry = entry.ok()?;
                let path = entry.path();
                let file_name = path.file_name()?.to_string_lossy();
                if !file_name.starts_with(LOG_FILE_PREFIX)
                    || path.extension().and_then(|ext| ext.to_str()) != Some(LOG_FILE_EXTENSION)
                {
                    return None;
                }
                let metadata = entry.metadata().ok()?;
                Some(LogFileRecord {
                    path,
                    bytes: metadata.len(),
                    modified_at: metadata.modified().unwrap_or(UNIX_EPOCH),
                })
            })
            .collect::<Vec<_>>();
        records.sort_by(|left, right| {
            left.modified_at
                .cmp(&right.modified_at)
                .then_with(|| left.path.cmp(&right.path))
        });
        records
    }
}

struct LogFileRecord {
    path: PathBuf,
    bytes: u64,
    modified_at: SystemTime,
}

pub fn shared() -> &'static DiagnosticLogger {
    static LOGGER: OnceLock<DiagnosticLogger> = OnceLock::new();
    LOGGER.get_or_init(DiagnosticLogger::new)
}

pub fn configure_default() -> Option<PathBuf> {
    let directory = default_log_dir().ok()?;
    shared().configure(DiagnosticLoggerConfig::new(directory.clone()));
    Some(directory)
}

pub fn default_log_dir() -> io::Result<PathBuf> {
    #[cfg(test)]
    if let Some(path) = std::env::var_os("FINDINMEDIA_TEST_DATA_DIR") {
        return Ok(log_dir_for_data_dir(&PathBuf::from(path)));
    }

    let project_dirs = ProjectDirs::from("com", "findinmedia", "FindInMedia")
        .ok_or_else(|| io::Error::other("could not resolve platform data directory"))?;
    Ok(log_dir_for_data_dir(project_dirs.data_dir()))
}

pub fn log_dir_for_data_dir(data_dir: &Path) -> PathBuf {
    data_dir.join("Logs")
}

pub fn install_panic_hook() {
    static INSTALL: Once = Once::new();
    INSTALL.call_once(|| {
        let previous = std::panic::take_hook();
        std::panic::set_hook(Box::new(move |panic_info| {
            let location = panic_info.location();
            let message = panic_info
                .payload()
                .downcast_ref::<&str>()
                .map(|message| (*message).to_string())
                .or_else(|| panic_info.payload().downcast_ref::<String>().cloned())
                .unwrap_or_else(|| "non-string panic payload".to_string());
            error(
                "app",
                "app.panic",
                fields([
                    ("message", DiagnosticLogFieldValue::error(message)),
                    (
                        "location",
                        DiagnosticLogFieldValue::public_string(
                            location
                                .map(|location| {
                                    format!(
                                        "{}:{}:{}",
                                        location.file(),
                                        location.line(),
                                        location.column()
                                    )
                                })
                                .unwrap_or_else(|| "unknown".to_string()),
                        ),
                    ),
                ]),
            );
            shared().flush();
            previous(panic_info);
        }));
    });
}

#[allow(dead_code)]
pub fn debug(category: &str, event: &str, fields: DiagnosticFields) {
    shared().log(DiagnosticLogLevel::Debug, category, event, fields);
}

pub fn diagnostic(category: &str, event: &str, fields: DiagnosticFields) {
    shared().log(DiagnosticLogLevel::Diagnostic, category, event, fields);
}

pub fn info(category: &str, event: &str, fields: DiagnosticFields) {
    shared().log(DiagnosticLogLevel::Info, category, event, fields);
}

pub fn warning(category: &str, event: &str, fields: DiagnosticFields) {
    shared().log(DiagnosticLogLevel::Warning, category, event, fields);
}

pub fn error(category: &str, event: &str, fields: DiagnosticFields) {
    shared().log(DiagnosticLogLevel::Error, category, event, fields);
}

pub fn fields<const N: usize>(pairs: [(&str, DiagnosticLogFieldValue); N]) -> DiagnosticFields {
    pairs
        .into_iter()
        .map(|(key, value)| (key.to_string(), value))
        .collect()
}

pub fn no_fields() -> DiagnosticFields {
    DiagnosticFields::new()
}

pub fn encoded_line(event: &DiagnosticLogEvent) -> Option<Vec<u8>> {
    for (max_string_length, max_array_values) in [
        (MAX_STRING_LENGTH, MAX_ARRAY_VALUES),
        (REDUCED_MAX_STRING_LENGTH, REDUCED_MAX_ARRAY_VALUES),
    ] {
        let capped = event.capped(max_string_length, max_array_values);
        let mut line = serde_json::to_vec(&capped).ok()?;
        line.push(b'\n');
        if line.len() <= MAX_LINE_BYTES {
            return Some(line);
        }
    }

    let fallback = DiagnosticLogEvent::new(
        event.level,
        "diagnosticLog",
        "diagnosticLog.eventTooLarge",
        fields([
            (
                "originalCategory",
                DiagnosticLogFieldValue::public_string(event.category.clone()),
            ),
            (
                "originalEvent",
                DiagnosticLogFieldValue::public_string(event.event.clone()),
            ),
            (
                "fieldCount",
                DiagnosticLogFieldValue::public_usize(event.fields.len()),
            ),
        ]),
    );
    let mut line = serde_json::to_vec(&fallback).ok()?;
    line.push(b'\n');
    Some(line)
}

fn append_line(path: &Path, line: &[u8]) -> io::Result<()> {
    let mut file = OpenOptions::new().create(true).append(true).open(path)?;
    file.write_all(line)
}

fn now_unix_millis() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis()
        .min(u128::from(u64::MAX)) as u64
}

fn is_false(value: &bool) -> bool {
    !*value
}

#[cfg(unix)]
fn set_private_directory_permissions(path: &Path) {
    use std::os::unix::fs::PermissionsExt;
    let _ = fs::set_permissions(path, fs::Permissions::from_mode(0o700));
}

#[cfg(not(unix))]
fn set_private_directory_permissions(_path: &Path) {}

#[cfg(unix)]
fn set_private_file_permissions(path: &Path) {
    use std::os::unix::fs::PermissionsExt;
    let _ = fs::set_permissions(path, fs::Permissions::from_mode(0o600));
}

#[cfg(not(unix))]
fn set_private_file_permissions(_path: &Path) {}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::Value;
    use std::time::Duration;

    fn temp_log_dir(name: &str) -> PathBuf {
        std::env::temp_dir().join(format!(
            "findinmedia-diagnostics-{name}-{}",
            now_unix_millis()
        ))
    }

    fn read_events(logger: &DiagnosticLogger) -> Vec<Value> {
        logger.flush();
        logger
            .current_log_file_paths()
            .into_iter()
            .flat_map(|path| {
                fs::read_to_string(path)
                    .unwrap_or_default()
                    .lines()
                    .map(str::to_string)
                    .collect::<Vec<_>>()
            })
            .filter_map(|line| serde_json::from_str::<Value>(&line).ok())
            .collect()
    }

    #[test]
    fn event_line_encodes_privacy_and_typed_fields() {
        let event = DiagnosticLogEvent::new(
            DiagnosticLogLevel::Warning,
            "search",
            "search.failed",
            fields([
                ("query", DiagnosticLogFieldValue::query("secret search")),
                (
                    "path",
                    DiagnosticLogFieldValue::path("/Users/example/private.mov"),
                ),
                ("count", DiagnosticLogFieldValue::public_i64(42)),
                ("ok", DiagnosticLogFieldValue::public_bool(false)),
            ]),
        );

        let line = encoded_line(&event).expect("line");
        let json = String::from_utf8(line).expect("utf8");

        assert!(json.contains("\"privacy\":\"query\""));
        assert!(json.contains("\"privacy\":\"path\""));
        assert!(json.contains("\"privacy\":\"public\""));
        assert!(json.contains("\"type\":\"integer\""));
        assert!(json.contains("\"type\":\"boolean\""));
    }

    #[test]
    fn event_line_truncates_large_string_fields() {
        let event = DiagnosticLogEvent::new(
            DiagnosticLogLevel::Info,
            "test",
            "test.large",
            fields([(
                "payload",
                DiagnosticLogFieldValue::private("x".repeat(MAX_STRING_LENGTH + 10)),
            )]),
        );

        let line = encoded_line(&event).expect("line");
        let json: Value = serde_json::from_slice(&line).expect("json");
        let payload = &json["fields"]["payload"];

        assert_eq!(payload["truncated"], true);
        assert_eq!(payload["originalLength"], (MAX_STRING_LENGTH + 10) as u64);
    }

    #[test]
    fn logger_rotates_and_prunes_log_files() {
        let directory = temp_log_dir("rotation");
        let logger = DiagnosticLogger::new();
        logger.configure(DiagnosticLoggerConfig {
            directory: directory.clone(),
            max_total_bytes: 4_000,
            max_file_bytes: 700,
            max_age: Duration::from_secs(60 * 60),
        });

        for index in 0..16 {
            logger.log(
                DiagnosticLogLevel::Info,
                "test",
                "test.rotation",
                fields([
                    ("index", DiagnosticLogFieldValue::public_i64(index)),
                    ("payload", DiagnosticLogFieldValue::private("x".repeat(240))),
                ]),
            );
        }

        let paths = logger.current_log_file_paths();
        assert!(paths.len() > 1);
        let total_bytes = paths
            .iter()
            .map(|path| path.metadata().map(|metadata| metadata.len()).unwrap_or(0))
            .sum::<u64>();
        assert!(total_bytes <= 4_000);
        let _ = fs::remove_dir_all(directory);
    }

    #[test]
    fn logger_prunes_age_expired_log_files() {
        let directory = temp_log_dir("age-retention");
        fs::create_dir_all(&directory).expect("directory");
        let stale_file = directory.join("diagnostic-log-stale.jsonl");
        fs::write(&stale_file, "{}\n").expect("stale file");
        thread::sleep(Duration::from_millis(2));

        let logger = DiagnosticLogger::new();
        logger.configure(DiagnosticLoggerConfig {
            directory: directory.clone(),
            max_total_bytes: 20_000,
            max_file_bytes: 20_000,
            max_age: Duration::ZERO,
        });

        logger.flush();
        assert!(!stale_file.exists());
        let _ = fs::remove_dir_all(directory);
    }

    #[test]
    fn logger_drops_low_severity_events_under_backpressure() {
        let directory = temp_log_dir("backpressure");
        let logger = DiagnosticLogger::new();
        logger.configure(DiagnosticLoggerConfig {
            directory: directory.clone(),
            max_total_bytes: 200_000,
            max_file_bytes: 200_000,
            max_age: Duration::from_secs(60 * 60),
        });
        logger
            .pending_events
            .store(MAX_PENDING_EVENTS, Ordering::Relaxed);

        logger.log(
            DiagnosticLogLevel::Info,
            "test",
            "test.dropped",
            no_fields(),
        );
        logger.pending_events.store(0, Ordering::Relaxed);
        logger.log(
            DiagnosticLogLevel::Warning,
            "test",
            "test.warning",
            no_fields(),
        );

        let events = read_events(&logger);
        assert!(events
            .iter()
            .any(|event| event["event"] == "diagnosticLog.droppedEvents"));
        assert!(events.iter().any(|event| event["event"] == "test.warning"));
        assert!(!events.iter().any(|event| event["event"] == "test.dropped"));
        let _ = fs::remove_dir_all(directory);
    }

    #[test]
    fn logger_swallows_write_failures() {
        let directory = temp_log_dir("write-failure");
        fs::write(&directory, "not a directory").expect("file");
        let logger = DiagnosticLogger::new();
        logger.configure(DiagnosticLoggerConfig::new(directory.clone()));

        logger.log(
            DiagnosticLogLevel::Error,
            "test",
            "test.writeFailure",
            no_fields(),
        );
        logger.flush();

        assert!(directory.is_file());
        let _ = fs::remove_file(directory);
    }
}
