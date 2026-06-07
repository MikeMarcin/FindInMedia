use assert_cmd::Command;
use predicates::prelude::*;
use std::path::PathBuf;

#[test]
fn imports_searches_and_exports_local_caption() {
    let data_dir = tempfile::tempdir().unwrap();
    let fixture = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures/simple.vtt")
        .canonicalize()
        .unwrap();

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["import-caption"])
        .arg(&fixture)
        .args(["--title", "Simple Demo"])
        .assert()
        .success()
        .stdout(predicate::str::contains("Imported media: 1"))
        .stdout(predicate::str::contains("Indexed: yes"));

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["search", "rollback networking"])
        .assert()
        .success()
        .stdout(predicate::str::contains("[00:03] Simple Demo"))
        .stdout(predicate::str::contains("[[rollback networking]]"));

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["transcript", "media", "1", "--format", "markdown"])
        .assert()
        .success()
        .stdout(predicate::str::contains("# Simple Demo"))
        .stdout(predicate::str::contains("[00:01] Welcome to the demo."));

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["open", "segment", "1", "--print"])
        .assert()
        .success()
        .stdout(predicate::str::contains("simple.vtt"))
        .stdout(predicate::str::contains("timestamp: 00:01"));
}
