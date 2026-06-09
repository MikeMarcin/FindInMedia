use assert_cmd::Command;
use predicates::prelude::*;
#[cfg(feature = "semantic")]
use std::fs;
#[cfg(all(feature = "semantic", unix))]
use std::os::unix::fs::PermissionsExt;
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

#[cfg(feature = "semantic")]
#[test]
fn exports_local_llm_training_dataset_from_library() {
    let data_dir = tempfile::tempdir().unwrap();
    let fixture = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures/simple.vtt")
        .canonicalize()
        .unwrap();
    let training_path = data_dir.path().join("training.jsonl");

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["import-caption"])
        .arg(&fixture)
        .args(["--title", "Simple Demo"])
        .assert()
        .success();

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["semantic", "local-llm", "export-training"])
        .args(["--out"])
        .arg(&training_path)
        .assert()
        .success()
        .stdout(predicate::str::contains("Training media: 1"))
        .stdout(predicate::str::contains("Training examples:"));

    let training = fs::read_to_string(training_path).unwrap();
    assert!(training.contains("\"messages\""));
    assert!(training.contains("\"metadata\""));
    assert!(training.contains("Simple Demo"));
    assert!(training.contains("indexed media library"));
}

#[cfg(feature = "semantic")]
#[test]
fn semantic_models_import_records_onnx_layout_metadata() {
    let data_dir = tempfile::tempdir().unwrap();
    let model_dir = tempfile::tempdir().unwrap();
    let onnx_path = model_dir.path().join("model_optimized.onnx");
    fs::write(&onnx_path, b"not a real model").unwrap();

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["semantic", "models", "import"])
        .args(["--kind", "embedding"])
        .args(["--model-key", "fixture-fastembed"])
        .args(["--provider", "fastembed-local"])
        .args(["--dims", "384"])
        .args(["--distance-metric", "cosine"])
        .args(["--path"])
        .arg(model_dir.path())
        .args(["--onnx-file", "model_optimized.onnx"])
        .assert()
        .success()
        .stdout(predicate::str::contains("Imported Embedding model"));

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["semantic", "models", "list", "--json"])
        .assert()
        .success()
        .stdout(predicate::str::contains(
            "\"model_key\": \"fixture-fastembed\"",
        ))
        .stdout(predicate::str::contains(
            "\\\"onnx_file\\\":\\\"model_optimized.onnx\\\"",
        ))
        .stdout(predicate::str::contains("\\\"tokenizer_root\\\":\\\".\\\""))
        .stdout(predicate::str::contains("\\\"kind\\\":\\\"local\\\""));
}

#[cfg(feature = "semantic")]
#[test]
fn ask_allow_degraded_falls_back_to_lexical_when_semantic_profile_is_unavailable() {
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
        .success();

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args([
            "ask",
            "rollback networking",
            "--profile",
            "missing-profile",
            "--allow-degraded",
        ])
        .assert()
        .success()
        .stdout(predicate::str::contains("Simple Demo"))
        .stdout(predicate::str::contains("Evidence:"))
        .stdout(predicate::str::contains("fell back to lexical retrieval"));
}

#[cfg(feature = "semantic")]
#[test]
fn search_allow_degraded_retries_planned_lexical_when_semantic_profile_is_unavailable() {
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
        .success();

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args([
            "search",
            "There was a video where rollback networking happened",
            "--hybrid",
            "--profile",
            "missing-profile",
            "--allow-degraded",
            "--offline",
        ])
        .assert()
        .success()
        .stdout(predicate::str::contains("[00:03] Simple Demo"))
        .stdout(predicate::str::contains("[[rollback]]"))
        .stdout(predicate::str::contains("[[networking]]"))
        .stderr(predicate::str::contains(
            "fell back to planned lexical retrieval",
        ));
}

#[cfg(all(feature = "semantic", unix))]
#[test]
fn local_llm_train_records_trained_model_manifest() {
    let data_dir = tempfile::tempdir().unwrap();
    let dataset = data_dir.path().join("training.jsonl");
    let trainer = data_dir.path().join("trainer.sh");
    fs::write(&dataset, "{\"messages\":[]}\n").unwrap();
    fs::write(
        &trainer,
        "#!/bin/sh\nif [ ! -f \"$FIM_LLM_TRAINING_DATASET\" ]; then exit 2; fi\n",
    )
    .unwrap();
    let mut permissions = fs::metadata(&trainer).unwrap().permissions();
    permissions.set_mode(0o755);
    fs::set_permissions(&trainer, permissions).unwrap();

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["semantic", "local-llm", "train"])
        .args(["--dataset"])
        .arg(&dataset)
        .args(["--model-key", "library-context-model"])
        .args(["--command"])
        .arg(&trainer)
        .assert()
        .success()
        .stdout(predicate::str::contains("Trainer completed successfully"))
        .stdout(predicate::str::contains("Model key: library-context-model"));

    let manifest =
        fs::read_to_string(data_dir.path().join("local-llm/trained-model.json")).unwrap();
    assert!(manifest.contains("\"model_key\": \"library-context-model\""));
    assert!(manifest.contains("\"dataset_path\""));
    assert!(manifest.contains("\"dataset_sha256\""));
    assert!(manifest.contains("\"trained_at_unix_seconds\""));

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["semantic", "local-llm", "status"])
        .assert()
        .success()
        .stdout(predicate::str::contains(
            "Local LLM trained model: library-context-model",
        ))
        .stdout(predicate::str::contains("Dataset SHA-256:"));
}

#[cfg(all(feature = "semantic", unix))]
#[test]
fn local_llm_train_marks_manifest_current_for_exported_library_dataset() {
    let data_dir = tempfile::tempdir().unwrap();
    let fixture = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
        .join("../../tests/fixtures/simple.vtt")
        .canonicalize()
        .unwrap();
    let dataset = data_dir.path().join("library-training.jsonl");
    let trainer = data_dir.path().join("trainer.sh");

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["import-caption"])
        .arg(&fixture)
        .args(["--title", "Simple Demo"])
        .assert()
        .success();

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["semantic", "local-llm", "export-training"])
        .args(["--out"])
        .arg(&dataset)
        .assert()
        .success();

    fs::write(
        &trainer,
        "#!/bin/sh\nif [ ! -f \"$FIM_LLM_TRAINING_DATASET\" ]; then exit 2; fi\n",
    )
    .unwrap();
    let mut permissions = fs::metadata(&trainer).unwrap().permissions();
    permissions.set_mode(0o755);
    fs::set_permissions(&trainer, permissions).unwrap();

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["semantic", "local-llm", "train"])
        .args(["--dataset"])
        .arg(&dataset)
        .args(["--model-key", "library-context-model"])
        .args(["--command"])
        .arg(&trainer)
        .assert()
        .success()
        .stdout(predicate::str::contains("Library fingerprint:"))
        .stdout(predicate::str::contains("Training examples:"));

    let manifest =
        fs::read_to_string(data_dir.path().join("local-llm/trained-model.json")).unwrap();
    assert!(manifest.contains("\"library_fingerprint_sha256\""));
    assert!(manifest.contains("\"training_examples\""));

    Command::cargo_bin("fim")
        .unwrap()
        .args(["--data-dir"])
        .arg(data_dir.path())
        .args(["semantic", "local-llm", "status"])
        .assert()
        .success()
        .stdout(predicate::str::contains("Library status: current"));
}
