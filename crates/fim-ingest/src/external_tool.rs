use std::path::Path;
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
        let mut command = Command::new(program);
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
