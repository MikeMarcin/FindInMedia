use std::collections::HashSet;
use std::env;
use std::path::{Path, PathBuf};
use std::process::Command;
use thiserror::Error;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ToolOutput {
    pub status: i32,
    pub stdout: String,
    pub stderr: String,
}

#[derive(Debug, Error)]
pub enum ExternalToolError {
    #[error(
        "{program} was not found. Install {program} or set {override_env}; searched: {searched}"
    )]
    NotFound {
        program: String,
        override_env: String,
        searched: String,
    },
    #[error("failed to start {program}: {source}")]
    Start {
        program: String,
        source: std::io::Error,
    },
    #[error("{program} failed with status {status}; args: {args}; stderr: {stderr_excerpt}")]
    Failed {
        program: String,
        status: i32,
        args: String,
        stderr_excerpt: String,
    },
    #[error("{program} was canceled")]
    Canceled { program: String },
}

pub trait ToolRunner {
    fn run(
        &self,
        program: &str,
        args: &[String],
        working_dir: Option<&Path>,
    ) -> Result<ToolOutput, ExternalToolError>;
}

#[derive(Debug, Default, Clone, Copy)]
pub struct ExternalToolRunner;

impl ToolRunner for ExternalToolRunner {
    fn run(
        &self,
        program: &str,
        args: &[String],
        working_dir: Option<&Path>,
    ) -> Result<ToolOutput, ExternalToolError> {
        let executable =
            resolve_tool_program(program).ok_or_else(|| ExternalToolError::NotFound {
                program: program.to_string(),
                override_env: override_env_name(program),
                searched: tool_search_summary(program),
            })?;
        let mut command = Command::new(&executable);
        command.args(args);
        if let Some(working_dir) = working_dir {
            command.current_dir(working_dir);
        }

        let output = command
            .output()
            .map_err(|source| ExternalToolError::Start {
                program: program.to_string(),
                source,
            })?;
        let status = output.status.code().unwrap_or(-1);
        let stdout = String::from_utf8_lossy(&output.stdout).into_owned();
        let stderr = String::from_utf8_lossy(&output.stderr).into_owned();

        if !output.status.success() {
            return Err(ExternalToolError::Failed {
                program: program.to_string(),
                status,
                args: sanitize_args(args),
                stderr_excerpt: stderr_excerpt(&stderr),
            });
        }

        Ok(ToolOutput {
            status,
            stdout,
            stderr,
        })
    }
}

pub fn resolve_tool_program(program: &str) -> Option<PathBuf> {
    if let Ok(value) = env::var(override_env_name(program)) {
        let trimmed = value.trim();
        if !trimmed.is_empty() {
            return Some(PathBuf::from(trimmed));
        }
    }

    if program.contains(std::path::MAIN_SEPARATOR)
        || program.contains('/')
        || program.contains('\\')
    {
        return Some(PathBuf::from(program));
    }

    for directory in external_tool_search_dirs() {
        for candidate in executable_candidates(&directory, program) {
            if candidate.is_file() {
                return Some(candidate);
            }
        }
    }

    None
}

pub fn override_env_name(program: &str) -> String {
    let suffix = program
        .chars()
        .map(|ch| {
            if ch.is_ascii_alphanumeric() {
                ch.to_ascii_uppercase()
            } else {
                '_'
            }
        })
        .collect::<String>();
    format!("FINDINMEDIA_{suffix}")
}

pub fn tool_search_summary(program: &str) -> String {
    let mut entries = vec![format!("${}", override_env_name(program))];
    entries.extend(
        external_tool_search_dirs()
            .into_iter()
            .map(|path| path.to_string_lossy().into_owned()),
    );
    entries.join(", ")
}

fn external_tool_search_dirs() -> Vec<PathBuf> {
    let mut seen = HashSet::new();
    let mut directories = Vec::new();

    if let Some(paths) = env::var_os("PATH") {
        for path in env::split_paths(&paths) {
            push_unique_dir(&mut directories, &mut seen, path);
        }
    }

    if let Some(home) = env::var_os("HOME").map(PathBuf::from) {
        push_unique_dir(&mut directories, &mut seen, home.join(".local/bin"));
        push_unique_dir(&mut directories, &mut seen, home.join("bin"));
    }

    for directory in [
        "/opt/homebrew/bin",
        "/usr/local/bin",
        "/opt/local/bin",
        "/usr/bin",
        "/bin",
        "/usr/sbin",
        "/sbin",
    ] {
        push_unique_dir(&mut directories, &mut seen, PathBuf::from(directory));
    }

    #[cfg(debug_assertions)]
    push_unique_dir(&mut directories, &mut seen, PathBuf::from("/tmp/fim-bin"));

    directories
}

fn push_unique_dir(directories: &mut Vec<PathBuf>, seen: &mut HashSet<String>, directory: PathBuf) {
    let key = directory.to_string_lossy().into_owned();
    if seen.insert(key) {
        directories.push(directory);
    }
}

fn executable_candidates(directory: &Path, program: &str) -> Vec<PathBuf> {
    let candidate = directory.join(program);
    #[cfg(windows)]
    {
        if Path::new(program).extension().is_some() {
            vec![candidate]
        } else {
            vec![candidate, directory.join(format!("{program}.exe"))]
        }
    }
    #[cfg(not(windows))]
    {
        vec![candidate]
    }
}

pub fn sanitize_args(args: &[String]) -> String {
    args.iter()
        .map(|arg| {
            if arg.len() > 180 {
                format!("{}...", &arg[..180])
            } else {
                arg.clone()
            }
        })
        .collect::<Vec<_>>()
        .join(" ")
}

fn stderr_excerpt(stderr: &str) -> String {
    let excerpt = stderr.lines().take(12).collect::<Vec<_>>().join("\n");
    if excerpt.len() > 1_000 {
        format!("{}...", &excerpt[..1_000])
    } else {
        excerpt
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn builds_override_env_name_from_program() {
        assert_eq!(override_env_name("yt-dlp"), "FINDINMEDIA_YT_DLP");
        assert_eq!(override_env_name("whisper-cli"), "FINDINMEDIA_WHISPER_CLI");
    }

    #[test]
    fn resolves_explicit_program_paths_without_searching() {
        let path = if cfg!(windows) {
            r"C:\tools\yt-dlp.exe"
        } else {
            "/tmp/custom-yt-dlp"
        };
        assert_eq!(resolve_tool_program(path), Some(PathBuf::from(path)));
    }
}
