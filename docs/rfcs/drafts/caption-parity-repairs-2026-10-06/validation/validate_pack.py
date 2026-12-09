#!/usr/bin/env python3
"""Read-only draft checks, with optional pack-local report/checksum writes.

Uses authoritative installed plan/card engines; a limited portable-schema checker
is solely for locally authored case/output schemas. No adoption, product build,
private library, network, subprocess tool effect or runtime-acceptance claim.
"""
import argparse
import base64
import copy
import hashlib
import importlib
import json
import math
import re
import sqlite3
import subprocess
import sys
from collections import Counter
from datetime import datetime, timezone
from pathlib import Path
from urllib.parse import unquote, urlsplit

sys.dont_write_bytecode = True
PACK = Path(__file__).resolve().parents[1]
ROOT = PACK.parents[3]
KIT = ROOT / ".agents/skills/implement-rfc"
RESULTS = []
ANNOTATIONS = {"$schema", "$id", "title", "description"}
KEYWORDS = ANNOTATIONS | {"$ref", "$defs", "type", "const", "enum", "anyOf", "required", "properties", "additionalProperties", "items", "uniqueItems", "minLength", "maxLength", "minItems", "maxItems", "minProperties", "maxProperties", "minimum", "maximum", "pattern"}
SCHEMA_CACHE = {}


class Invalid(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise Invalid(message)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def load(path):
    def invalid_number(value):
        raise Invalid(f"Non-finite JSON number in {path}: {value}")
    return json.loads(path.read_text(encoding="utf-8"), parse_constant=invalid_number)


def contained_path(base, name, boundary):
    path = (base / name).resolve()
    require(path.is_relative_to(boundary.resolve()), f"Path escapes expected boundary: {name}")
    require(path.is_file(), f"Missing file: {name}")
    return path


def checked(name, action):
    try:
        detail = action()
        RESULTS.append(dict(check=name, status="pass", detail=detail))
    except Exception as error:
        RESULTS.append(dict(check=name, status="fail", error=str(error)))


def schema_file(path):
    path = path.resolve()
    require(path.is_relative_to((PACK / "schemas").resolve()), "Schema reference escaped the bundle")
    if path not in SCHEMA_CACHE:
        SCHEMA_CACHE[path] = load(path)
    return SCHEMA_CACHE[path]


def reference(rule, origin):
    parts = urlsplit(rule["$ref"])
    require(not parts.scheme and not parts.netloc and not parts.query, "Remote/unsupported schema reference")
    target = (origin.parent / unquote(parts.path)).resolve() if parts.path else origin
    result = schema_file(target)
    if parts.fragment:
        require(parts.fragment.startswith("/"), "Only JSON Pointer schema fragments supported")
        for part in unquote(parts.fragment)[1:].split("/"):
            result = result[part.replace("~1", "/").replace("~0", "~")]
    return result, target


def schema_vocabulary(rule, origin, seen=None):
    seen = set() if seen is None else seen
    require(isinstance(rule, (dict, bool)), "Schema rule must be object/boolean")
    if isinstance(rule, bool):
        return
    require(not (set(rule) - KEYWORDS), f"Unsupported schema keywords: {sorted(set(rule)-KEYWORDS)}")
    if "$ref" in rule:
        tag = (str(origin), rule["$ref"])
        if tag not in seen:
            seen.add(tag)
            next_rule, target = reference(rule, origin)
            schema_vocabulary(next_rule, target, seen)
    for key in ("properties", "$defs"):
        for nested in rule.get(key, {}).values():
            schema_vocabulary(nested, origin, seen)
    for key in ("items", "additionalProperties"):
        if isinstance(rule.get(key), (dict, bool)):
            schema_vocabulary(rule[key], origin, seen)
    for nested in rule.get("anyOf", []):
        schema_vocabulary(nested, origin, seen)


def valid_type(value, kind):
    return {
        "null": value is None,
        "boolean": type(value) is bool,
        "integer": type(value) is int,
        "number": type(value) in (int, float) and math.isfinite(value),
        "string": isinstance(value, str),
        "array": isinstance(value, list),
        "object": isinstance(value, dict),
    }.get(kind, False)


def equal_json(left, right):
    return type(left) is type(right) and left == right


def validate(value, rule, origin, where="$", depth=0):
    require(depth < 64, "Schema recursion limit")
    if isinstance(rule, bool):
        require(rule, f"{where}: forbidden by schema")
        return
    if "$ref" in rule:
        nested, target = reference(rule, origin)
        validate(value, nested, target, where, depth+1)
    if "type" in rule:
        require(valid_type(value, rule["type"]), f"{where}: expected {rule['type']}")
    if "const" in rule:
        require(equal_json(value, rule["const"]), f"{where}: wrong const")
    if "enum" in rule:
        require(any(equal_json(value, x) for x in rule["enum"]), f"{where}: wrong enum")
    if "anyOf" in rule:
        successes = 0
        for candidate in rule["anyOf"]:
            try:
                validate(value, candidate, origin, where, depth+1)
                successes += 1
            except Invalid:
                pass
        require(successes, f"{where}: no anyOf branch")
    if isinstance(value, str):
        require(len(value) >= rule.get("minLength", 0), f"{where}: string too short")
        require(len(value) <= rule.get("maxLength", math.inf), f"{where}: string too long")
        if "pattern" in rule:
            require(re.search(rule["pattern"], value) is not None, f"{where}: pattern mismatch")
    if type(value) in (int, float):
        require(math.isfinite(value), f"{where}: non-finite number")
        require(value >= rule.get("minimum", -math.inf), f"{where}: below minimum")
        require(value <= rule.get("maximum", math.inf), f"{where}: above maximum")
    if isinstance(value, list):
        require(len(value) >= rule.get("minItems", 0), f"{where}: too few items")
        require(len(value) <= rule.get("maxItems", math.inf), f"{where}: too many items")
        if rule.get("uniqueItems"):
            require(len(value) == len({json.dumps(x,sort_keys=True) for x in value}), f"{where}: duplicate items")
        if "items" in rule:
            for index, item in enumerate(value):
                validate(item, rule["items"], origin, f"{where}[{index}]", depth+1)
    if isinstance(value, dict):
        require(len(value) >= rule.get("minProperties", 0), f"{where}: too few properties")
        require(len(value) <= rule.get("maxProperties", math.inf), f"{where}: too many properties")
        for key in rule.get("required", []):
            require(key in value, f"{where}: missing {key}")
        for key, item in value.items():
            properties = rule.get("properties", {})
            if key in properties:
                validate(item, properties[key], origin, f"{where}.{key}", depth+1)
            else:
                additional = rule.get("additionalProperties", True)
                require(additional is not False, f"{where}: unknown field {key}")
                if isinstance(additional, dict):
                    validate(item, additional, origin, f"{where}.{key}", depth+1)


def validate_document(value, schema_name):
    origin = PACK / schema_name
    validate(value, schema_file(origin), origin)


def kit_modules():
    sys.path.insert(0, str(KIT / "scripts"))
    return importlib.import_module("milestone_plan_contract"), importlib.import_module("board_model")


def canonical_checks():
    plan_contract, board = kit_modules()
    plan = load(PACK / "milestone-plan.json")
    cards = {}
    rfcs = {}
    for path in (PACK / "issues/10-backlog").glob("*.md"):
        matter = board.parse_matter(path.read_bytes(), path)
        errors = board.schema_errors(matter.values, path, {})
        require(not errors, f"Card schema errors at {path}: {errors}")
        require(matter.values["status"] == "Backlog", "Draft card status is not proposed Backlog")
        require(matter.values["metadata"]["authoring_only"] is True, "Missing authoring-only card status")
        require(matter.values["id"] not in cards, "Duplicate draft card ID")
        cards[matter.values["id"]] = matter.values
    for path in (PACK / "rfcs").glob("*.md"):
        matter = board.parse_matter(path.read_bytes(), path)
        rid = matter.values["id"]
        require(re.fullmatch(r"RFC-DRAFT-\d{4}", rid) is not None, "Nonprovisional RFC ID")
        require(matter.values["status"] == "Proposed", "Draft RFC is not proposed")
        body = "".join(matter.lines[matter.end+1:])
        labels = re.findall(r"(?<![\w-])AC\d{2}(?![\w-])", body)
        require(all(count == 1 for count in Counter(labels).values()), f"Repeated criterion token in {rid}")
        require(labels, "No criteria found")
        require(rid not in rfcs, "Duplicate draft RFC ID")
        rfcs[rid] = set(labels)
    errors = plan_contract.validate_plan(plan, {"issues":cards,"rfcs":list(rfcs)})
    require(not errors, f"Canonical plan errors: {errors}")
    require((PACK / "MILESTONES.md").read_text() == plan_contract.render(plan), "Generated milestone view differs from exact JSON")
    require(len(cards) == 8 and len(rfcs) == 4, "Expected four RFCs/eight cards")
    closeouts = Counter(rid for card in cards.values() for rid in card.get("closeout_for", []))
    require(closeouts == Counter({rid:1 for rid in rfcs}), "Not exactly one proposed closeout per RFC")
    represented = Counter()
    issues = Counter()
    for milestone in plan["milestones"]:
        for item in milestone["work"]:
            if "issue" in item:
                issues[item["issue"]] += 1
            else:
                rid = item["rfc"]
                for label in item["criteria"]:
                    require(label in rfcs[rid], f"Unknown criterion {rid}:{label}")
                    represented[rid,label] += 1
    expected = {(rid,label) for rid,labels in rfcs.items() for label in labels}
    require(set(represented) == expected and set(represented.values()) == {1}, "Plan selectors do not cover every criterion exactly once")
    require(issues == Counter({iid:1 for iid in cards}), "Card coverage not exactly once in plan")
    for iid,card in cards.items():
        for rid,labels in card["metadata"]["criterion_coverage"].items():
            require(set(labels) == rfcs[rid], f"Card {iid} does not cover its RFC criteria")
        require(set(card["depends_on"]) <= set(cards), f"Unresolved card dependencies: {iid}")
        require(iid not in card["depends_on"], "Self card dependency")
    visiting, visited = set(), set()
    def visit(iid):
        require(iid not in visiting, "Card dependency cycle")
        if iid in visited:
            return
        visiting.add(iid)
        for dependency in cards[iid]["depends_on"]:
            visit(dependency)
        visiting.remove(iid)
        visited.add(iid)
    for iid in cards:
        visit(iid)
    for name in ("milestone-plan.schema.json","issue-card.schema.json"):
        require(sha(PACK / "schemas" / name) == sha(KIT / "schemas" / name), "Canonical copied schema differs")
    for name, relative in (("offline-plan-example.json","examples/milestone-plans/milestone-plan.json"),("offline-entrypoint-example.md","examples/milestone-plans/IMPLEMENTATION_PROMPT.md")):
        require(sha(PACK / "sources/originals" / name) == sha(KIT / relative), "Preserved kit example differs")
    require(plan["coverage"] == "complete" and not plan["unplanned_work"], "Defined scope not fully decomposed")
    return dict(kit="installed implement-rfc engines", rfcs=len(rfcs), cards=len(cards), criterion_selectors=len(expected), milestone_ids=[m["id"] for m in plan["milestones"]], repeated_criterion_labels=0, live_binding=False, runtime_acceptance=False)


def portable_checks():
    schema_names = sorted(p for p in (PACK / "schemas").glob("*.json") if p.name not in {"milestone-plan.schema.json","issue-card.schema.json"})
    for path in schema_names:
        schema_vocabulary(schema_file(path), path)
    validate_document(load(PACK / "pack-manifest.json"),"schemas/pack-manifest.schema.json")
    validate_document(load(PACK / "fixtures/caption-parity-cases.json"),"schemas/regression-cases.schema.json")
    examples = load(PACK / "fixtures/outputs/INDEX.json")["examples"]
    for example in examples:
        value = load(contained_path(PACK, example["path"], PACK))
        validate_document(value, example["schema"])
        output_semantics(value, example["artifact_opt_in"])
    negative_checks = []
    sample = load(PACK / "fixtures/outputs/search-expanded.json")
    bad = copy.deepcopy(sample);bad["schema"] = "rust-compatible-array"
    negative_checks.append(("wrong wire schema",bad,"schemas/caption-search.schema.json",False))
    bad = copy.deepcopy(sample);bad["hits"][0]["media"]["local_path"] = "/synthetic/private/forbidden"
    negative_checks.append(("unknown local path field",bad,"schemas/caption-search.schema.json",False))
    bad = copy.deepcopy(sample);bad["page"]["returned"] = 2
    negative_checks.append(("wrong page count",bad,"schemas/caption-search.schema.json",False))
    bad = copy.deepcopy(sample);bad["hits"][0]["identity"]["media_id"] = "9223372036854775808"
    negative_checks.append(("ID overflow",bad,"schemas/caption-search.schema.json",False))
    bad = copy.deepcopy(sample);bad["hits"][0]["media"]["duration_basis"] = "unknown"
    negative_checks.append(("fabricated duration relationship",bad,"schemas/caption-search.schema.json",False))
    bad = copy.deepcopy(sample);bad["hits"][0]["match"]["ranges"][0]["end_utf8"] = 1
    negative_checks.append(("reversed match range",bad,"schemas/caption-search.schema.json",False))
    bad = load(PACK / "fixtures/outputs/transcript-artifacts.json")
    negative_checks.append(("raw on default output",bad,"schemas/caption-transcript.schema.json",False))
    bad = copy.deepcopy(bad);bad["source_artifacts"]["caption"]["byte_count"] += 1
    negative_checks.append(("artifact byte count mismatch",bad,"schemas/caption-transcript.schema.json",True))
    bad = load(PACK / "fixtures/outputs/transcript-unicode.json");bad["cues"][0]["token_clocks"][0]["begin_utf8"] = 4
    negative_checks.append(("split UTF8 codepoint",bad,"schemas/caption-transcript.schema.json",False))
    for label,value,schema_name,opt_in in negative_checks:
        rejected = False
        try:
            validate_document(value,schema_name)
            output_semantics(value,opt_in)
        except Invalid:
            rejected = True
        require(rejected, f"Negative example was accepted: {label}")
    return dict(local_schema_files=len(schema_names), synthetic_examples=len(examples), distinguishing_negative_examples=len(negative_checks), supported_keywords=sorted(KEYWORDS), full_json_schema_conformance=False, implementation_serializer_exercised=False)


def byte_limit(value, maximum, label):
    require(len(value.encode()) <= maximum, f"{label}: UTF8 byte limit exceeded")


def decimal_id(value):
    require(re.fullmatch(r"[1-9][0-9]{0,18}", value) is not None and int(value) <= 9223372036854775807, "ID/revision outside signed64")


def media_semantics(media):
    decimal_id(media["media_id"]);decimal_id(media["caption_revision"])
    byte_limit(media["title"],1024,"title")
    if media["creator"] is not None:
        byte_limit(media["creator"],256,"creator")
    reported = media["reported_source_duration_ms"]
    require((reported is None) == (media["duration_basis"] == "unknown"), "Duration null/basis mismatch")
    if media["canonical_source_uri"] is not None:
        require(re.fullmatch(r"https://www\.youtube\.com/watch\?v=[A-Za-z0-9_-]{11}",media["canonical_source_uri"]) is not None,"Unsafe canonical source URI")
    provenance = media["provenance"]
    for tag in ("requested_language","observed_language"):
        if provenance[tag] is not None:
            byte_limit(provenance[tag],64,tag)
    if provenance["evidence_state"] == "legacy_cleaned":
        require(provenance["original_caption_sha256"] is None and provenance["track_kind"] == "unknown" and reported is None, "Fabricated legacy evidence")
    else:
        require(provenance["original_caption_sha256"] is not None,"Captured caption hash absent")


def valid_range(text, begin, end, label):
    raw = text.encode()
    require(0 <= begin < end <= len(raw), f"{label}: invalid byte range")
    try:
        raw[:begin].decode();raw[:end].decode()
    except UnicodeDecodeError:
        raise Invalid(f"{label}: range splits UTF8 codepoint") from None


def chapter_semantics(chapter, reported=None):
    byte_limit(chapter["title"],256,"chapter title")
    if reported is not None:
        require(chapter["start_ms"] < reported,"Chapter start outside reported duration")
    if chapter["end_ms"] is not None:
        require(chapter["end_ms"] > chapter["start_ms"],"Reversed chapter interval")
        require(reported is None or chapter["end_ms"] <= reported,"Chapter end outside reported duration")


def output_semantics(value, opt_in):
    require("source_artifacts" not in value or opt_in,"Original artifacts present without explicit opt-in")
    for warning in value["warnings"]:
        byte_limit(warning["message"],512,"warning")
    if "page" in value:
        items = value["hits"] if "hits" in value else value["media"]
        require(value["page"]["returned"] == len(items) <= value["page"]["limit"],"Page count inconsistent")
        if value["truncated"]:
            require(not value["complete"] and value["page"]["has_more"] and value["warnings"],"Hidden page truncation")
    if "hits" in value:
        byte_limit(value["query"]["text"],512,"query")
        for hit in value["hits"]:
            media_semantics(hit["media"])
            ident = hit["identity"]
            decimal_id(ident["media_id"]);decimal_id(ident["caption_revision"])
            require(ident["media_id"] == hit["media"]["media_id"] and ident["caption_revision"] == hit["media"]["caption_revision"],"Hit identity/media revision disagree")
            require(ident["cue_ordinal"] == hit["cue_ordinal"] < hit["media"]["cue_count"],"Hit cue identity disagree")
            require(ident["token_begin_utf8"] < ident["token_end_utf8"],"Reversed token identity")
            require(hit["cue_start_ms"] <= hit["anchor_ms"] < hit["cue_end_ms"],"Anchor outside cue")
            byte_limit(hit["excerpt"],1024,"excerpt")
            for span in hit["match"]["ranges"]:
                valid_range(hit["excerpt"],span["begin_utf8"],span["end_utf8"],"excerpt match")
            if hit["chapter"] is not None:
                chapter_semantics(hit["chapter"],hit["media"]["reported_source_duration_ms"])
    elif isinstance(value["media"],list):
        for media in value["media"]:
            media_semantics(media)
    else:
        media_semantics(value["media"])
        require(len(value["cues"]) == value["media"]["cue_count"],"Transcript cue count inconsistent")
        require(value["media"]["caption_end_ms"] == max((c["end_ms"] for c in value["cues"]),default=0),"Caption end differs from cue end")
        previous_start = -1
        for chapter in value["chapters"]:
            chapter_semantics(chapter,value["media"]["reported_source_duration_ms"])
            require(chapter["start_ms"] > previous_start,"Chapter starts not strictly ordered")
            previous_start = chapter["start_ms"]
        for index,cue in enumerate(value["cues"]):
            require(cue["ordinal"] == index and cue["start_ms"] < cue["end_ms"],"Cue ordinal/window invalid")
            byte_limit(cue["text"],16384,"cue")
            for clock in cue["token_clocks"]:
                valid_range(cue["text"],clock["begin_utf8"],clock["end_utf8"],"token clock")
                require(cue["start_ms"] <= clock["start_ms"] < cue["end_ms"],"Token clock outside cue")
        artifacts = value.get("source_artifacts",{})
        for kind,artifact in artifacts.items():
            if artifact is None:
                continue
            data = base64.b64decode(artifact["data_base64"],validate=True)
            maximum = 2097152 if kind == "metadata" else 33554432
            require(len(data) == artifact["byte_count"] <= maximum,"Artifact byte count/limit mismatch")
            require(hashlib.sha256(data).hexdigest() == artifact["sha256"],"Artifact hash mismatch")
            if kind == "caption":
                require(artifact["sha256"] == value["media"]["provenance"]["original_caption_sha256"],"Caption artifact disagrees with provenance")


def fixture_checks():
    manifest = load(PACK / "fixtures/caption-parity-cases.json")
    fixtures = {item["id"]:item for item in manifest["fixtures"]}
    require(len(fixtures) == len(manifest["fixtures"]),"Duplicate fixture ID")
    for item in fixtures.values():
        path = contained_path(PACK,item["path"],PACK)
        require(sha(path) == item["sha256"] and path.stat().st_size == item["bytes"],"Fixture hash/count mismatch")
        require(not item["runtime_proof"] and item["origin"] == "synthetic-author","Fixture incorrectly claims proof")
    selected = load(PACK / "sources/audit-selection.json")
    audit_ids = {f["id"] for f in selected["features"]}
    covered = set()
    historical_count = 0
    case_ids = set()
    for case in manifest["cases"]:
        require(case["id"] not in case_ids,"Duplicate regression case ID");case_ids.add(case["id"])
        require(set(case["inputs"]) <= set(fixtures),"Unknown fixture input")
        require(set(case["audit_ids"]) <= audit_ids,"Unknown selected audit row")
        require(not case["runtime_accepted"],"Invented runtime acceptance")
        for rid,labels in case["criteria"].items():
            covered.update((rid,label) for label in labels)
        receipts = case["baseline"]["receipts"]
        require(bool(receipts) == (case["baseline"]["kind"] == "historical_runtime"),"Historical proof classification mismatch")
        for receipt in receipts:
            path = contained_path(ROOT,receipt["path"],ROOT / "artifacts/audits/rust-to-qt-2026-10-06")
            require(sha(path) == receipt["sha256"],"Historical receipt changed")
            require(receipt["case"] in {item["case"] for item in load(path)["observations"]},"Receipt names nonexistent observation")
            historical_count += 1
    plan = load(PACK / "milestone-plan.json")
    selected_criteria = {(item["rfc"],label) for milestone in plan["milestones"] for item in milestone["work"] if "rfc" in item for label in item["criteria"]}
    require(covered == selected_criteria,"Fixture criteria do not cover exactly defined plan criteria")
    caption_observations = load(ROOT / "artifacts/audits/rust-to-qt-2026-10-06/verification/caption-observations.json")["observations"]
    originals = {"caption-spelling":"spelling","prefix-fallback":"prefix","inline-word-clock":"marker-after"}
    for observed in caption_observations:
        if observed["case"] in originals:
            require((PACK / fixtures[originals[observed["case"]]]["path"]).read_bytes() == observed["fixture"].encode(),"Baseline reproduction fixture changed")
    return dict(original_synthetic_inputs=len(fixtures),regression_cases=len(case_ids),criterion_coverage=len(covered),historical_receipt_references=historical_count,product_feature_tests_executed=0)


def sql_check():
    connection = sqlite3.connect(":memory:")
    try:
        connection.executescript((PACK / "fixtures/legacy-schema.sql").read_text())
        require(connection.execute("PRAGMA application_id").fetchone()[0] == 0x46494d51,"Synthetic Qt identity wrong")
        require(connection.execute("PRAGMA user_version").fetchone()[0] == 1,"Synthetic version not legacy1")
        require(connection.execute("PRAGMA integrity_check").fetchone()[0] == "ok","Synthetic SQL integrity failed")
        require(not connection.execute("PRAGMA foreign_key_check").fetchall(),"Synthetic FK violation")
        require(connection.execute("SELECT rowid FROM fim_fts WHERE fim_fts MATCH 'rollback'").fetchall() == [(11,)],"Synthetic FTS wrong")
        text = connection.execute("SELECT text FROM passages WHERE id=11").fetchone()[0].encode()
        spans = connection.execute("SELECT ordinal,begin_byte,end_byte FROM spans WHERE passage_id=11 ORDER BY ordinal").fetchall()
        for ordinal,begin,end in spans:
            cue = connection.execute("SELECT text FROM cues WHERE media_id=7 AND ordinal=?",(ordinal,)).fetchone()[0].encode()
            require(text[begin:end] == cue,"Synthetic span does not equal cue")
        return dict(sqlite_version=sqlite3.sqlite_version,storage="in_memory",identity="FIMQ",version=1,fts5=True,product_upgrade_executed=False)
    except sqlite3.OperationalError as error:
        if "fts5" in str(error).lower():
            return dict(blocked="Python SQLite lacks FTS5; no install attempted",product_upgrade_executed=False)
        raise
    finally:
        connection.close()


def anchors(path):
    result = set()
    seen = Counter()
    fenced = False
    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith("```"):
            fenced = not fenced
        if fenced or not re.match(r"^#{1,6} ",line):
            continue
        title = re.sub(r"^#{1,6} ","",line).strip()
        slug = re.sub(r"[^\w\- ]","",title.lower()).replace(" ","-")
        number = seen[slug];seen[slug]+=1
        result.add(slug if number == 0 else f"{slug}-{number}")
    return result


def link_checks():
    count = 0
    excluded = []
    for path in PACK.rglob("*.md"):
        if "sources/originals" in path.relative_to(PACK).as_posix():
            excluded.append(path.relative_to(PACK).as_posix())
            continue
        for match in re.finditer(r"\[[^\]\n]*\]\(([^)\n]+)\)",path.read_text()):
            destination = match.group(1).strip().strip("<>")
            url = urlsplit(destination)
            require(not url.scheme or url.scheme in {"https","http","mailto"},f"Unknown link scheme: {destination}")
            if url.scheme or url.netloc:
                continue
            target = (path.parent / unquote(url.path)).resolve() if url.path else path
            require(target.exists(),f"Broken link in {path.relative_to(PACK)}: {destination}")
            fragment = unquote(url.fragment)
            if re.fullmatch(r"L[0-9]+",fragment):
                require(1 <= int(fragment[1:]) <= len(target.read_text().splitlines()),f"Invalid source line in {destination}")
            elif fragment and target.suffix.lower() == ".md":
                require(fragment in anchors(target),f"Broken heading link in {path.relative_to(PACK)}: {destination}")
            count += 1
    manifest = load(PACK / "pack-manifest.json")
    pointers = [manifest[key] for key in ("milestone_plan","milestone_view","entrypoint","decision_record","amendment","fixture_manifest")]+manifest["rfcs"]+manifest["cards"]
    for name in pointers:
        contained_path(PACK,name,PACK)
    return dict(authored_local_links=count,manifest_pointers=len(pointers),preserved_originals_excluded_from_contextual_relative_link_check=excluded,external_links_fetched=0)


def baseline_checks():
    baseline = load(PACK / "sources/baseline.json")
    for item in baseline["inputs"]+baseline["installed_skill_sources"]:
        require(sha(ROOT / item["path"]) == item["sha256"],f"Baseline input changed: {item['path']}")
    head = subprocess.run(["git","rev-parse","HEAD"],cwd=ROOT,check=True,capture_output=True,text=True).stdout.strip()
    require(head == baseline["observed_head"],"Observed HEAD moved")
    status = subprocess.run(["git","status","--porcelain","--untracked-files=no"],cwd=ROOT,check=True,capture_output=True,text=True).stdout.splitlines()
    changed = sorted(line[3:] for line in status)
    require(changed == sorted(baseline["tracked_initial_changes"]),"Tracked change scope differs from initial unrelated edits")
    return dict(captured_inputs_unchanged=len(baseline["inputs"]),installed_sources_unchanged=len(baseline["installed_skill_sources"]),observed_head=head,tracked_initial_changes_preserved=changed,implementation_baseline_captured=False)


def checksum_text():
    excluded = {"validation/SHA256SUMS","validation/checks.json"}
    files = sorted(path for path in PACK.rglob("*") if path.is_file() and path.relative_to(PACK).as_posix() not in excluded and "__pycache__" not in path.parts)
    return "".join(f"{sha(path)}  {path.relative_to(PACK).as_posix()}\n" for path in files)


def checksum_check(write_requested):
    path = PACK / "validation/SHA256SUMS"
    current = checksum_text()
    if write_requested:
        path.write_text(current)
    require(path.exists() and path.read_text() == current,"Checksums missing/outdated; explicitly run --write-checksums after owned draft edits")
    return dict(files=len(current.splitlines()),self_and_mutable_check_report_excluded=True,regenerated=write_requested)


def offline_command():
    command = [sys.executable,"-B",str(KIT / "examples/milestone-plans/validate.py"),str(PACK / "milestone-plan.json")]
    run = subprocess.run(command,cwd=ROOT,capture_output=True,text=True)
    require(run.returncode == 0,f"Installed offline command failed: {run.stderr}")
    return dict(command=command,exit_code=run.returncode,stdout=run.stdout.strip(),stderr=run.stderr.strip(),unchecked_by_offline_helper=["actual live selectors","semantic acceptance truth","owner choices","execution eligibility"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write-checksums",action="store_true")
    args = parser.parse_args()
    checked("installed_offline_plan_command",offline_command)
    checked("canonical_plan_cards_and_draft_criterion_coverage",canonical_checks)
    checked("portable_schemas_and_synthetic_output_semantics",portable_checks)
    checked("original_fixtures_historical_receipts_and_criterion_mapping",fixture_checks)
    checked("synthetic_legacy_SQL_fixture_consistency",sql_check)
    # Create the mutable report before link checks; no acceptance fields are involved.
    report_path = PACK / "validation/checks.json"
    if not report_path.exists():
        report_path.write_text("{}\n")
    checked("authored_links_and_manifest_pointers",link_checks)
    checked("captured_baseline_and_tracked_scope_unchanged",baseline_checks)
    checked("pack_checksums",lambda:checksum_check(args.write_checksums))
    failed = [item["check"] for item in RESULTS if item["status"] == "fail"]
    report = dict(schema="findinmedia.caption-parity-draft-checks.v1",checked_at_utc=datetime.now(timezone.utc).isoformat(),kind="local_authoring_validation",python=sys.version.split()[0],status="fail" if failed else "pass",checks=RESULTS,design_decisions={"D01":"open","D02":"open"},confirmation="not_recorded",execution_eligibility="not_assessed",product_implementation_executed=False,product_feature_runtime_acceptance=False,product_build_tests_repeated=False,remaining_qualification=["Owner storage/timing profile answers and affected contract reconciliation","Actual authorized candidate dev/core-only/library-only routes","Current native accessibility/keyboard/delivery observation","Public CLI, stop/child/restart/fault/upgrade/projection/privacy courses","Real service/acoustic/model/other-platform/chess behavior outside authored proof"],uploads_executed=False)
    report_path.write_text(json.dumps(report,indent=2)+"\n")
    print(json.dumps(dict(status=report["status"],checks=len(RESULTS),failed=failed,report=report_path.relative_to(ROOT).as_posix())))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
