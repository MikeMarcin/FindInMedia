#!/usr/bin/env python3
"""Create original small synthetic draft specimens; never edit product code/data.

Initial authoring helper, refusing overwrite. It is not a product test generator.
"""
import base64
import copy
import hashlib
import json
from pathlib import Path

PACK = Path(__file__).resolve().parents[1]
ROOT = PACK.parents[3]
CREATED = []


def write(name, value):
    path = PACK / name
    if path.exists():
        raise RuntimeError(f"Refusing to overwrite {path}")
    path.parent.mkdir(parents=True, exist_ok=True)
    data = (json.dumps(value, ensure_ascii=False, indent=2) + "\n").encode() if isinstance(value, (dict, list)) else value.encode() if isinstance(value, str) else value
    path.write_bytes(data)
    CREATED.append(name)
    return data


def sha(data):
    return hashlib.sha256(data).hexdigest()


fixture_records = []


def fixture(fid, name, value, fmt):
    data = write("fixtures/" + name, value)
    fixture_records.append(dict(id=fid, path="fixtures/" + name, format=fmt, sha256=sha(data), bytes=len(data), origin="synthetic-author", runtime_proof=False))
    return data


spelling = fixture("spelling", "caption-spelling.vtt", "WEBVTT\n\n00:00:30.000 --> 00:00:35.000\ncalled meeps architecture\n", "vtt")
prefix = fixture("prefix", "prefix-fallback.vtt", "WEBVTT\n\n00:00:10.000 --> 00:00:20.000\nnetworking explained\n", "vtt")
exact = fixture("exact", "exact-controls.vtt", "WEBVTT\n\n00:00:01.000 --> 00:00:03.000\nmips architecture\n\n00:00:04.000 --> 00:00:06.000\nnetwor literal token\n\n00:00:07.000 --> 00:00:09.000\n日本語 exact café &amp; literal\n", "vtt")
after = fixture("marker-after", "marker-after.vtt", "WEBVTT\n\n00:00:10.000 --> 00:00:20.000\nintro networking<00:00:15.500><c> explained</c>\n", "vtt")
before = fixture("marker-before", "marker-before.vtt", "WEBVTT\n\n00:00:10.000 --> 00:00:20.000\nintro <00:00:15.500><c>networking explained</c>\n", "vtt")
unicode = fixture("unicode-markup", "unicode-markup.vtt", b'\xef\xbb\xbfWEBVTT\r\n\r\n00:00:10.000 --> 00:00:20.000\r\n<v Synthetic Speaker>caf\xc3\xa9 &amp; <00:00:15.500>\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e networking</v>\r\n', "vtt")
invalid = fixture("invalid-markers", "invalid-markers.vtt", "WEBVTT\n\n00:00:10.000 --> 00:00:20.000\nintro <00:00:17.000>networking <00:00:16.000>explained\n\n00:00:30.000 --> 00:00:35.000\n<00:00:40.000>outside marker\n", "vtt")
rolling = fixture("rolling", "rolling-auto.vtt", "WEBVTT\n\n00:00:02.000 --> 00:00:04.000\nrollback networking\n\n00:00:04.000 --> 00:00:06.000\nrollback networking works\n", "vtt")
repeat = fixture("repeat-controls", "repeat-controls.vtt", "WEBVTT\n\n00:00:02.000 --> 00:00:04.000\nrollback networking\n\n00:00:04.000 --> 00:00:06.000\nrollback networking\n\n00:00:12.000 --> 00:00:14.000\nrollback networking works\n", "vtt")
distinct = fixture("distinct-clocks", "distinct-utterance.vtt", "WEBVTT\n\n00:00:02.000 --> 00:00:04.500\n<00:00:02.100>rollback <00:00:03.000>networking\n\n00:00:04.000 --> 00:00:06.000\n<00:00:04.100>rollback <00:00:05.000>networking works\n", "vtt")
fraction = fixture("short-fractions", "short-fractions.srt", "1\n00:00:01,2 --> 00:00:02,34\nshort fraction\n\n2\n00:00:03,456 --> 00:00:04,5\nsecond cue\n", "srt")
phrase = fixture("cross-cue", "cross-cue.vtt", "WEBVTT\n\n00:00:10.000 --> 00:00:12.000\n<00:00:11.000>rolling\n\n00:00:12.000 --> 00:00:14.000\n<00:00:12.500>caption context\n", "vtt")
metadata_value = dict(id="abcdefghijk", title="Synthetic caption example", uploader="Synthetic fixture author", webpage_url="https://www.youtube.com/watch?v=abcdefghijk", duration=120, chapters=[dict(title="Synthetic introduction", start_time=0, end_time=12), dict(title="Synthetic second chapter", start_time=12, end_time=120)], subtitles={"en": [{"ext": "srt"}], "en-GB": [{"ext": "vtt"}]}, automatic_captions={"en": [{"ext": "vtt"}]})
metadata = fixture("metadata", "source-metadata.json", metadata_value, "json")
fixture("invalid-metadata", "invalid-metadata.json.txt", '{"duration": nope, "title": "bounded invalid synthetic metadata"}\n', "invalid-json")
fixture("candidates", "candidate-catalog.json", {
    "requested_language": "en",
    "candidates": [
        dict(filename="captions.en-GB.vtt", observed_language="en-GB", kind="manual", format="vtt", readable=True),
        dict(filename="captions.en.srt", observed_language="en", kind="manual", format="srt", readable=True),
        dict(filename="captions.en.auto.vtt", observed_language="en", kind="automatic", format="vtt", readable=True),
        dict(filename="captions.fr.vtt", observed_language="fr", kind="manual", format="vtt", readable=True),
    ],
    "expected_filename": "captions.en.srt",
    "ambiguity_control": {"candidate": "captions.en.vtt", "tag_in_manual_and_auto": True, "candidate_specific_kind_evidence": False, "expected_kind": "unknown"},
    "regional_order_is_not_parity_requirement": True,
}, "json")

sql = """-- Synthetic Qt schema-1 fixture captured from Library constructor at audit HEAD.
PRAGMA application_id=0x46494d51;
PRAGMA user_version=1;
PRAGMA foreign_keys=ON;
CREATE TABLE media(id INTEGER PRIMARY KEY, source_key TEXT NOT NULL UNIQUE,
 title TEXT NOT NULL, playback_uri TEXT NOT NULL, cue_count INTEGER NOT NULL,
 duration_ms INTEGER NOT NULL);
CREATE TABLE cues(media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,
 ordinal INTEGER NOT NULL, start_ms INTEGER NOT NULL CHECK(start_ms>=0),
 end_ms INTEGER NOT NULL CHECK(end_ms>start_ms), text TEXT NOT NULL CHECK(length(text)>0),
 PRIMARY KEY(media_id,ordinal));
CREATE TABLE passages(id INTEGER PRIMARY KEY, media_id INTEGER NOT NULL REFERENCES media(id)
 ON DELETE CASCADE,text TEXT NOT NULL);
CREATE INDEX passages_media ON passages(media_id);
CREATE TABLE spans(passage_id INTEGER NOT NULL REFERENCES passages(id) ON DELETE CASCADE,
 ordinal INTEGER NOT NULL,begin_byte INTEGER NOT NULL,end_byte INTEGER NOT NULL,
 PRIMARY KEY(passage_id,ordinal));
CREATE VIRTUAL TABLE fim_fts USING fts5(text,content='passages',content_rowid='id',
 tokenize='unicode61 remove_diacritics 2');
CREATE TRIGGER passage_insert AFTER INSERT ON passages BEGIN
 INSERT INTO fim_fts(rowid,text) VALUES(new.id,new.text); END;
CREATE TRIGGER passage_delete AFTER DELETE ON passages BEGIN
 INSERT INTO fim_fts(fim_fts,rowid,text) VALUES('delete',old.id,old.text); END;
INSERT INTO media VALUES(7,'https://www.youtube.com/watch?v=abcdefghijk#captions=en',
 'Synthetic legacy caption','https://www.youtube.com/watch?v=abcdefghijk',2,6000);
INSERT INTO cues VALUES(7,0,2000,4000,'rollback networking');
INSERT INTO cues VALUES(7,1,4000,6000,'rollback networking works');
INSERT INTO passages VALUES(11,7,'rollback networking rollback networking works');
INSERT INTO spans VALUES(11,0,0,19);
INSERT INTO spans VALUES(11,1,20,45);
"""
fixture("legacy-schema", "legacy-schema.sql", sql, "sql")

draft = lambda n: f"RFC-DRAFT-010{n}"
cases = []


def case(cid, title, criteria, inputs, expected, audit=(), historical=None, source=False, decisions=(), proof=()):
    references = []
    if historical:
        filename, observation, claim = historical
        reference = ROOT / "artifacts/audits/rust-to-qt-2026-10-06/verification" / filename
        references = [dict(path=reference.relative_to(ROOT).as_posix(), sha256=sha(reference.read_bytes()), case=observation, claim=claim)]
    cases.append(dict(id=cid, title=title, criteria={draft(n): labels for n, labels in criteria.items()}, inputs=inputs, audit_ids=list(audit), baseline=dict(kind="historical_runtime" if historical else "source_review" if source else "new_synthetic_only", receipts=references), expected=expected, profile_dependencies=list(decisions), future_proof=list(proof), runtime_accepted=False))


case("CV01", "Explicit spelling recovery with an exact negative control", {1:["AC01","AC02"]}, ["spelling","exact"], {"query":"mips", "off_on_spelling_fixture":[], "on_on_spelling_fixture":[{"term":"meeps","class":"spelling","anchor_ms":30000}], "mixed_library_order":["exact","spelling"], "exact_meeps_off":"hit"}, ["S06"], ("caption-observations.json","caption-spelling","Qt mips empty; Rust mips/meeps matches; exact meeps works in both"), proof=["public_cli","native_intent","adapter_scope"])
case("CV02", "Prefix recovery distinguishes unfinished and completed terms", {1:["AC01","AC02"]}, ["prefix","exact"], {"query":"networ", "off_on_prefix_fixture":[], "on_on_prefix_fixture":[{"term":"networking","class":"prefix","anchor_ms":10000}], "completed_query_off":"hit", "mixed_library_order":["exact","prefix"]}, ["S07"], ("caption-observations.json","prefix-fallback","Qt networ empty, Rust hits; networking works in both"), proof=["public_cli","native_intent"])
case("CV03", "Literal/Unicode/phrase/invalid-flag preservation", {1:["AC01","AC04"]}, ["exact","cross-cue"], {"phrase_expansion_flag":"usage_error", "multiword_expansion_flag":"usage_error", "native_ineligible":"disabled_unchecked_reason", "unicode_exact":"preserved", "injection_like_literal":"escaped_bounded", "settings_bytes":"unchanged"}, ["S12","S15"], source=True, proof=["public_cli","native_keyboard_accessibility","core_only"])
case("CV04", "Scoped vocabulary, shared retrieval caps and stale/cancel behavior", {1:["AC02","AC03","AC04"]}, ["spelling","prefix","exact"], {"vocabulary_observations_max":4096, "spelling_candidates_max":8, "probes_max":3, "total_passages_max":2001, "cap":"visible_incomplete_has_more", "out_of_scope":"no_hits_or_vocabulary_terms", "newer_ticket":"wins", "stale_binding":"warn_suppress", "selection":"semantic"}, ["S06","S07","J04"], source=True, proof=["bounded_adapter_fault_double","public_cli_scope","host_ticket_stop","native_selection","dev"])
case("CE01", "Exact original bytes and trustworthy capture facts", {2:["AC01","AC05"]}, ["unicode-markup","metadata"], {"caption_sha256":sha(unicode), "caption_bytes":len(unicode), "metadata_sha256":sha(metadata), "original_bytes":"round_trip_exact_BOM_CRLF_markup", "raw_cue_map":"source_ordinal_to_cleaned_cue", "requested_vs_observed":"distinct", "logs":"no_raw_or_paths"}, ["I09","P05","P06"], source=True, decisions=["D01"], proof=["public_import","owning_worker_sqlite","default_projection_privacy"])
case("CE02", "Exact language and fallback without regional parity guess", {2:["AC02","AC05"]}, ["candidates","short-fractions","metadata"], {"selected_filename":"captions.en.srt", "ambiguous_kind":"unknown", "known_fr_for_en":"reject", "short_fraction_ms":[1200,2340,3456,4500], "untagged_downloader_without_evidence":"failure", "local_language_without_option":None}, ["I06","I07","I08"], source=True, decisions=["D01"], proof=["fake_downloader_public_cli","native_source_facts","parser"])
case("CE03", "Metadata status and duration do not fabricate a video clock", {2:["AC01","AC02"]}, ["rolling","metadata","invalid-metadata"], {"caption_end_ms":6000, "reported_source_duration_ms":120000, "duration_basis":"source_reported", "invalid_metadata":"retain_bounded_bytes_fields_null_warning", "over_2_MiB_metadata":"do_not_read_retain_warning", "missing_metadata":"caption_succeeds_warning", "chapter_count_max":500}, ["I10","I11","P05"], ("downloader-observations.json","rolling-and-metadata","Qt stores 6,000 ms caption end; Rust stores 120,000 source duration/artifacts/chapters"), decisions=["D01"], proof=["fake_downloader_public_cli","adapter_capture_limits"])
case("CE04", "Protected legacy upgrade and foreign/newer refusal", {2:["AC01","AC03"]}, ["legacy-schema"], {"preserve_media_id":"7", "preserve_source_key":True, "preserve_cues_and_fts":True, "legacy_evidence_state":"legacy_cleaned", "raw_originals":None, "reported_duration":None, "backup":"verified_before_mutation", "foreign_newer_negative":"unchanged_refusal", "older_binary":"version2_refusal", "recovery":"explicit_stopped_writer_backup_restore"}, ["P01","P02"], source=True, decisions=["D01"], proof=["disposable_sqlite_upgrade","fault_disk_stop","restart_backup_integrity"])
case("CE05", "Same-cleaned changed-raw atomic publication and catalog repair", {2:["AC04"],3:["AC03"]}, ["marker-before","marker-after"], {"cleaned_text":"intro networking explained", "raw_hashes_differ":True, "raw_change":"revision_advances", "precommit_fault":"old_all_fields_fts_revision", "postcommit_pre_catalog_attach":"new_caption_repair_one_membership", "mixed_generations":"forbidden"}, ["I02","J06","J07"], source=True, decisions=["D01","D02"], proof=["sqlite_fault_points","source_catalog_resume","context_stale_revision"])
case("CE06", "Public CLI stop-token/child/sibling lifecycle qualification", {2:["AC05"]}, ["rolling"], {"routes":["source resolve","import-youtube"], "sigint_terminal_and_child_exit_ms_max":3000, "children_max":2, "completed_siblings":"usable", "unfinished":"durable_cancelled", "batch_selection_max":200, "cumulative_ms_max":7200000, "stale_completion":"rejected"}, ["J04","J05","J06","J07"], source=True, decisions=["D01"], proof=["fake_child_public_cli_SIGINT","host_shutdown","resume_cumulative_budget"])
case("CM01", "Marker after the matched word exposes the design choice", {3:["AC01","AC04"]}, ["marker-after"], {"recommended_profile":"marker_starts_following_text", "networking":{"anchor_ms":10000,"basis":"cue_start"}, "explained":{"anchor_ms":15500,"basis":"inline_marker"}, "observed_legacy_networking_ms":15500, "observed_qt_networking_ms":10000, "acoustic_accuracy_claimed":False}, ["S09"], ("caption-observations.json","inline-word-clock","Qt networking 10,000; Rust following-tag extractor 15,500"), decisions=["D01","D02"], proof=["public_search","context_map","fake_open_target","json_export"])
case("CM02", "Marker before match, phrase, entity and resolved-token clocks", {3:["AC01","AC04"]}, ["marker-before","unicode-markup","cross-cue","spelling"], {"before_networking_ms":15500, "unicode_networking_ms":15500, "phrase_rolling_caption_first_token_ms":11000, "variant_anchor":"actual_resolved_token", "ranges":"UTF8_token_boundaries", "playback_lead_in":"seek_only"}, ["S09"], decisions=["D01","D02"], proof=["core_clock_maps","public_search_context","native_precise_time"])
case("CM03", "Malformed and legacy clocks fall back truthfully", {3:["AC01"]}, ["invalid-markers","legacy-schema"], {"nonmonotonic_cue_anchor_ms":10000, "out_of_window_cue_anchor_ms":30000, "invalid_refinement":"whole_cue_fallback_warning", "legacy_timing_basis":"legacy_cue_start", "never_invent_inline":True}, ["S09","P06"], decisions=["D01","D02"], proof=["core_clock_maps","public_search_json"])
case("CM04", "Known-auto rolling projection preserves transcript evidence", {3:["AC02","AC04"]}, ["rolling"], {"kind":"automatic", "derived_passage":"rollback networking works", "removed_prefix_tokens":2, "cleaned_cues":["rollback networking","rollback networking works"], "remaining_works_cue_ordinal":1, "raw_hash_unchanged":True}, ["I09"], ("downloader-observations.json","rolling-and-metadata","Qt duplicate prefix; Rust projected single prefix; raw differs in retention"), decisions=["D01","D02"], proof=["passage_map","public_search","all_transcript_formats"])
case("CM05", "Repeat/manual/unknown/distinct-clock negative controls", {3:["AC02"]}, ["rolling","repeat-controls","distinct-clocks"], {"manual_and_unknown":"no_removal", "full_identical_repeat":"preserved", "gap_repeat":"preserved", "known_distinct_later_token_clocks":"preserved", "shared_token_removal_max":64}, ["I09"], decisions=["D01","D02"], proof=["derived_projection","cue_lineage_clock_map"])
case("CM06", "Explicit offline rebuild and stale revision action protection", {3:["AC03","AC04"]}, ["marker-before","marker-after","legacy-schema"], {"selection_media_max":200, "network_calls":0, "legacy_missing_raw":"ineligible_refresh_explicit", "publish_failure":"old_complete_index", "revision_changed":"stale_context_open_export_reject", "selection":"repair_only_valid_lineage", "passage_bounds":{"cues":24,"bytes":4096,"window_ms":45000,"gap_ms":15000,"overlap_cues":2}}, ["S09","J06","J07"], source=True, decisions=["D01","D02"], proof=["public_rebuild_intent","fake_network_fail_on_call","stop_restart_fault","native_selection"])
case("RC01", "Portable search/list/transcript JSON and compatibility", {4:["AC01","AC05"]}, ["spelling","rolling","legacy-schema"], {"schemas":["findinmedia.caption-search.v1","findinmedia.caption-media.v1","findinmedia.caption-transcript.v1"], "ids":"positive_decimal_strings_signed64", "empty_page":"typed_empty_array", "full_transcript":"all_cues_beyond_visible100", "ordinary_outputs":"unchanged", "collections_json":"same_existing_shape_in_both_builds"}, ["CLI02","CLI03","CLI05","E04"], ("caption-observations.json","inline-word-clock","Qt structured search/list/transcript rejected at audit candidate"), decisions=["D01","D02"], proof=["public_cli_JSON_schema_semantics","desktop_enabled_library_only","default_settings_preservation"])
case("RC02", "Chapters/copy/open targets and source-clock boundaries", {4:["AC02"]}, ["metadata","rolling","marker-before"], {"networking_anchor_ms":15500, "chapter_start_ms":12000, "lead_in_ms":3000, "moment_copy_suffix":"t=15s", "moment_open_seek_ms":12500, "chapter_open_seek_ms":9000, "chapter_copy_suffix":"t=12s", "unsupported_local_link":"disabled_reason", "invalid_chapters":"warn_omit", "known_interval_gap":"no_label", "reported_duration_is_decoder_clock":False}, ["UI09","UI10","I11"], source=True, decisions=["D01","D02"], proof=["native_intent_fake_opener_clipboard","actual_native_keyboard_accessibility"])
case("RC03", "Literal matched-term rendering and stable native selection", {4:["AC03"]}, ["unicode-markup","spelling","metadata"], {"query_mips_highlight":"meeps", "offsets":"UTF8_to_Qt_safe", "metadata_markup":"literal_not_executable", "excerpt_bytes_max":1024, "system_palette_font_style":True, "selection":"semantic_after_update"}, ["UI08"], source=True, decisions=["D01","D02"], proof=["actual_native_observation","delegate_literal_bounds","keyboard_accessibility"])
case("RC04", "Explicit originals, unknown legacy and output-fault boundaries", {4:["AC01","AC04"]}, ["unicode-markup","metadata","legacy-schema"], {"default_artifacts":"absent", "default_local_paths_provider_urls":"absent", "explicit_artifacts":"base64_byte_count_SHA256_roundtrip", "legacy_unknowns":"null_status", "encoded_bytes_max":134217728, "overflow":"nonzero_not_truncated_success", "native_write_cancel":"prior_target_survives", "cli_interrupt":"nonzero_consumer_discard"}, ["CLI05","P05","P06"], source=True, decisions=["D01","D02"], proof=["public_cli_opt_in","output_counter_fault","QSaveFile_effect","revision_fault"])
case("RC05", "Integrated delivery proof cannot recycle baseline acceptance", {1:["AC04"],2:["AC05"],3:["AC04"],4:["AC05"]}, ["spelling","prefix","rolling","unicode-markup","legacy-schema"], {"candidate":"record_actual_revision_worktree_platform", "required_checks":["cmake --preset dev","cmake --build --preset dev","ctest --preset dev","core-only configure build tests"], "native_observation":"actual_current_candidate", "no_model_network_private_media_required":True, "historical_receipts":"baseline_only_not_acceptance", "chess":"existing_obligations_not_new_acceptance"}, [], decisions=["D01","D02"], proof=["integrated_public_cli","actual_native_delivery","dev_core_only_library_only","scoped_closeouts"])

write("fixtures/caption-parity-cases.json", dict(schema="findinmedia.caption-parity-cases.v1", authored_on="2026-10-06", description="Original synthetic inputs and conditional future expectations; no implementation executed", conditional_profiles={"D01":"recommended Qt schema 2, unselected", "D02":"recommended marker_starts_following_text, unselected"}, fixtures=fixture_records, cases=cases, external_runtime_coverage_claimed=False))

# Schema vocabulary is deliberately small and fully offline.
S = "https://json-schema.org/draft/2020-12/schema"


def obj(props, required=None):
    return {"type":"object", "properties":props, "required":list(props) if required is None else required, "additionalProperties":False}


def arr(items, max_items=None, minimum=0):
    value = {"type":"array", "items":items, "minItems":minimum}
    if max_items is not None:
        value["maxItems"] = max_items
    return value


def text(max_length=4096, minimum=0, pattern=None):
    value = {"type":"string", "minLength":minimum,"maxLength":max_length}
    if pattern:
        value["pattern"] = pattern
    return value


def enum(values):
    return {"type":"string","enum":values}


def nullable(value):
    return {"anyOf":[value,{"type":"null"}]}


def integer(maximum=9223372036854775807, minimum=0):
    return {"type":"integer","minimum":minimum,"maximum":maximum}


ID = text(19, 1, "^[1-9][0-9]{0,18}$")
HASH = text(64, 64, "^[0-9a-f]{64}$")
BOOL = {"type":"boolean"}
SAFE_URI = nullable(text(4096, 1, r"^https://www\.youtube\.com/watch\?v=[A-Za-z0-9_-]{11}$"))
TIME = integer()
WARNING = obj({"code":text(64,1,r"^[a-z][a-z0-9_]*$"),"message":text(512,1)})
PROVENANCE = obj({"evidence_state":enum(["captured","legacy_cleaned"]), "requested_language":nullable(text(64,1)), "observed_language":nullable(text(64,1)), "track_kind":enum(["manual","automatic","unknown"]), "metadata_capture":enum(["valid","invalid","unavailable","over_limit"]), "caption_format":enum(["vtt","srt","unknown"]), "original_caption_sha256":nullable(HASH)})
MEDIA = obj({"media_id":ID,"caption_revision":ID,"title":text(1024,1),"creator":nullable(text(256,1)),"cue_count":integer(200000),"caption_end_ms":TIME,"reported_source_duration_ms":nullable(TIME),"duration_basis":enum(["source_reported","unknown"]),"canonical_source_uri":SAFE_URI,"source_kind":enum(["local_caption","youtube","legacy_unknown"]),"provenance":PROVENANCE})
CHAPTER = obj({"title":text(256,1),"start_ms":TIME,"end_ms":nullable(TIME)})
RANGE = obj({"begin_utf8":integer(1024),"end_utf8":integer(1024)})
CLOCK = obj({"begin_utf8":integer(16384),"end_utf8":integer(16384),"start_ms":TIME,"basis":enum(["inline_marker","cue_start","legacy_cue_start"])})
PAGE = obj({"limit":integer(200,1),"returned":integer(200),"has_more":BOOL})
common = {"$schema":S,"title":"Caption output common definitions v1","$defs":{"media":MEDIA,"chapter":CHAPTER,"warning":WARNING,"page":PAGE,"range":RANGE,"clock":CLOCK}}
write("schemas/caption-common.schema.json",common)


def ref(name):
    return {"$ref":"caption-common.schema.json#/$defs/"+name}


identity = obj({"media_id":ID,"caption_revision":ID,"cue_ordinal":integer(199999),"token_begin_utf8":integer(16384),"token_end_utf8":integer(16384)})
match = obj({"class":enum(["exact","prefix","spelling"]),"query_terms":arr(text(512,1),32,1),"matched_terms":arr(text(512,1),32,1),"ranges":arr(ref("range"),32,1)})
hit = obj({"media":ref("media"),"identity":identity,"anchor_ms":TIME,"timing_basis":enum(["inline_marker","cue_start","legacy_cue_start"]),"cue_ordinal":integer(199999),"cue_start_ms":TIME,"cue_end_ms":TIME,"excerpt":text(1024,1),"match":match,"chapter":nullable(ref("chapter")),"score":{"type":"number"}})
search = obj({"schema":{"const":"findinmedia.caption-search.v1"},"query":obj({"text":text(512,1),"mode":enum(["all_words","exact_phrase","any_word"]),"caption_variants":BOOL,"scope":obj({"kind":enum(["global","media","collection","channel"]),"id":nullable(text(256,1))})}),"hits":arr(hit,200),"page":ref("page"),"complete":BOOL,"truncated":BOOL,"warnings":arr(ref("warning"),32)})
search.update({"$schema":S,"title":"FindInMedia Qt caption search v1"})
write("schemas/caption-search.schema.json",search)
media_schema = obj({"schema":{"const":"findinmedia.caption-media.v1"},"media":arr(ref("media"),200),"offset":integer(),"page":ref("page"),"complete":BOOL,"truncated":BOOL,"warnings":arr(ref("warning"),32)})
media_schema.update({"$schema":S,"title":"FindInMedia Qt caption media page v1"})
write("schemas/caption-media.schema.json",media_schema)
artifact = obj({"status":enum(["valid","invalid"]),"format":enum(["vtt","srt","json"]),"byte_count":integer(33554432,1),"sha256":HASH,"encoding":{"const":"base64"},"data_base64":text(44739244,4,r"^(?:[A-Za-z0-9+/]{4})*(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?$")})
cue = obj({"ordinal":integer(199999),"start_ms":TIME,"end_ms":TIME,"text":text(16384,1),"token_clocks":arr(ref("clock"),16384)})
transcript = obj({"schema":{"const":"findinmedia.caption-transcript.v1"},"media":ref("media"),"chapters":arr(ref("chapter"),500),"cues":arr(cue,200000),"derivation":obj({"profile":enum(["literal_v1","conservative_auto_v1"]),"removed_prefix_tokens":integer(12800000)}),"complete":BOOL,"warnings":arr(ref("warning"),32),"source_artifacts":obj({"caption":nullable(artifact),"metadata":nullable(artifact)})}, required=["schema","media","chapters","cues","derivation","complete","warnings"])
transcript.update({"$schema":S,"title":"FindInMedia Qt complete caption transcript v1"})
write("schemas/caption-transcript.schema.json",transcript)

manifest_props = {"schema":{"const":"findinmedia.caption-parity-pack.v1"},"id":{"const":"findinmedia-caption-parity-repairs-v1"},"version":{"const":1},"authored_on":text(10,10,r"^\d{4}-\d{2}-\d{2}$"),"status":{"const":"local-unadopted-draft"},"observed_head":text(40,40,r"^[0-9a-f]{40}$")}
for key in ("milestone_plan","milestone_view","entrypoint","decision_record","amendment","fixture_manifest"):
    manifest_props[key] = text(512,1)
manifest_props["rfcs"] = arr(text(512,1),4,4)
manifest_props["cards"] = arr(text(512,1),8,8)
for key in ("implementation_executed","live_adoption_executed","uploads_executed"):
    manifest_props[key] = {"const":False}
manifest_schema = obj(manifest_props);manifest_schema["$schema"] = S
write("schemas/pack-manifest.schema.json",manifest_schema)
record = obj({"id":text(64,1),"path":text(512,1),"format":enum(["vtt","srt","json","invalid-json","sql"]),"sha256":HASH,"bytes":integer(2097152,1),"origin":{"const":"synthetic-author"},"runtime_proof":{"const":False}})
receipt = obj({"path":text(512,1),"sha256":HASH,"case":text(64,1),"claim":text(2048,1)})
criterion_map = {"type":"object","minProperties":1,"additionalProperties":arr(text(4,4,r"^AC[0-9]{2}$"),5,1)}
case_schema = obj({"id":text(4,4,r"^(CV|CE|CM|RC)[0-9]{2}$"),"title":text(256,1),"criteria":criterion_map,"inputs":arr(text(64,1),16,1),"audit_ids":arr(text(64,1),32),"baseline":obj({"kind":enum(["historical_runtime","source_review","new_synthetic_only"]),"receipts":arr(receipt,8)}),"expected":{"type":"object","minProperties":1},"profile_dependencies":arr(enum(["D01","D02"]),2),"future_proof":arr(text(128,1),16,1),"runtime_accepted":{"const":False}})
regression_schema = obj({"schema":{"const":"findinmedia.caption-parity-cases.v1"},"authored_on":text(10,10,r"^\d{4}-\d{2}-\d{2}$"),"description":text(1024,1),"conditional_profiles":obj({"D01":text(256,1),"D02":text(256,1)}),"fixtures":arr(record,64,1),"cases":arr(case_schema,128,1),"external_runtime_coverage_claimed":{"const":False}});regression_schema["$schema"] = S
write("schemas/regression-cases.schema.json",regression_schema)

# Original illustrative output documents; content is generated from fixed synthetic inputs.
media_obj = dict(media_id="7",caption_revision="2",title="Synthetic caption example",creator="Synthetic fixture author",cue_count=2,caption_end_ms=6000,reported_source_duration_ms=120000,duration_basis="source_reported",canonical_source_uri="https://www.youtube.com/watch?v=abcdefghijk",source_kind="youtube",provenance=dict(evidence_state="captured",requested_language="en",observed_language="en",track_kind="automatic",metadata_capture="valid",caption_format="vtt",original_caption_sha256=sha(rolling)))
search_obj = dict(schema="findinmedia.caption-search.v1",query=dict(text="networ",mode="all_words",caption_variants=True,scope=dict(kind="global",id=None)),hits=[dict(media=media_obj,identity=dict(media_id="7",caption_revision="2",cue_ordinal=0,token_begin_utf8=9,token_end_utf8=19),anchor_ms=2000,timing_basis="cue_start",cue_ordinal=0,cue_start_ms=2000,cue_end_ms=4000,excerpt="rollback networking works",match={"class":"prefix","query_terms":["networ"],"matched_terms":["networking"],"ranges":[dict(begin_utf8=9,end_utf8=19)]},chapter=dict(title="Synthetic introduction",start_ms=0,end_ms=12000),score=-0.000001)],page=dict(limit=50,returned=1,has_more=False),complete=True,truncated=False,warnings=[])
write("fixtures/outputs/search-expanded.json",search_obj)
empty = copy.deepcopy(search_obj);empty["hits"]=[];empty["page"]["returned"]=0
write("fixtures/outputs/search-empty.json",empty)
truncated = copy.deepcopy(search_obj);truncated.update(complete=False,truncated=True,warnings=[dict(code="caption_expansion_truncated",message="Caption variants reached the scoped vocabulary bound.")]);truncated["page"]["has_more"]=True
write("fixtures/outputs/search-truncated.json",truncated)
write("fixtures/outputs/media-page.json",dict(schema="findinmedia.caption-media.v1",media=[media_obj],offset=0,page=dict(limit=50,returned=1,has_more=False),complete=True,truncated=False,warnings=[]))
legacy = copy.deepcopy(media_obj);legacy.update(media_id="9007199254740993",caption_revision="1",title="Synthetic legacy caption",creator=None,reported_source_duration_ms=None,duration_basis="unknown",canonical_source_uri=None,source_kind="legacy_unknown");legacy["provenance"].update(evidence_state="legacy_cleaned",requested_language=None,observed_language=None,track_kind="unknown",metadata_capture="unavailable",caption_format="unknown",original_caption_sha256=None)
write("fixtures/outputs/media-legacy.json",dict(schema="findinmedia.caption-media.v1",media=[legacy],offset=0,page=dict(limit=50,returned=1,has_more=False),complete=True,truncated=False,warnings=[]))
transcript_obj = dict(schema="findinmedia.caption-transcript.v1",media=media_obj,chapters=[dict(title="Synthetic introduction",start_ms=0,end_ms=12000),dict(title="Synthetic second chapter",start_ms=12000,end_ms=120000)],cues=[dict(ordinal=0,start_ms=2000,end_ms=4000,text="rollback networking",token_clocks=[]),dict(ordinal=1,start_ms=4000,end_ms=6000,text="rollback networking works",token_clocks=[])],derivation=dict(profile="conservative_auto_v1",removed_prefix_tokens=2),complete=True,warnings=[])
write("fixtures/outputs/transcript-default.json",transcript_obj)


def artifact_obj(data, fmt, status="valid"):
    return dict(status=status,format=fmt,byte_count=len(data),sha256=sha(data),encoding="base64",data_base64=base64.b64encode(data).decode())


with_artifacts = copy.deepcopy(transcript_obj);with_artifacts["source_artifacts"]=dict(caption=artifact_obj(rolling,"vtt"),metadata=artifact_obj(metadata,"json"))
write("fixtures/outputs/transcript-artifacts.json",with_artifacts)
legacy_transcript = copy.deepcopy(transcript_obj);legacy_transcript.update(media=legacy,chapters=[],derivation=dict(profile="literal_v1",removed_prefix_tokens=0));legacy_transcript["source_artifacts"]=dict(caption=None,metadata=None)
write("fixtures/outputs/transcript-legacy.json",legacy_transcript)
unicode_media = copy.deepcopy(media_obj);unicode_media.update(cue_count=1,caption_end_ms=20000);unicode_media["provenance"].update(track_kind="manual",original_caption_sha256=sha(unicode))
unicode_text = "café & 日本語 networking"
word_begin = len("café & 日本語 ".encode())
unicode_output = copy.deepcopy(transcript_obj);unicode_output.update(media=unicode_media,cues=[dict(ordinal=0,start_ms=10000,end_ms=20000,text=unicode_text,token_clocks=[dict(begin_utf8=word_begin,end_utf8=word_begin+len("networking"),start_ms=15500,basis="inline_marker")])],derivation=dict(profile="literal_v1",removed_prefix_tokens=0))
write("fixtures/outputs/transcript-unicode.json",unicode_output)
write("fixtures/outputs/INDEX.json",dict(schema="findinmedia.caption-output-examples.v1",origin="synthetic-author",runtime_proof=False,examples=[dict(path=f"fixtures/outputs/{name}.json",schema="schemas/"+kind+".schema.json",artifact_opt_in=opt) for name,kind,opt in [("search-expanded","caption-search",False),("search-empty","caption-search",False),("search-truncated","caption-search",False),("media-page","caption-media",False),("media-legacy","caption-media",False),("transcript-default","caption-transcript",False),("transcript-artifacts","caption-transcript",True),("transcript-legacy","caption-transcript",True),("transcript-unicode","caption-transcript",False)]]))

# Exact pointers in a compact human-readable map; historical audit snapshot stays unchanged.
selected = json.loads((PACK / "sources/audit-selection.json").read_text())
lines = ["# Source and historical runtime evidence", "", "Source review is captured at Qt HEAD `26399786eb6384a48f45876ab82b0f79709930ca` and local Rust history `b0925df95ef5a8d7e3bd12dc72dd5b0c5b78eb95`, without checkout/reset. Retained Rust DB/ingest/query/export crates are byte-identical to the history ref; Rust desktop source/UI differs, so desktop references below explicitly describe retained source at Qt HEAD. The [audit](../../../../../artifacts/audits/rust-to-qt-2026-10-06/REPORT.md) records verified revision/callable-route caveats. [Baseline hashes](baseline.json) identify exact input bytes. Ten preexisting MASK/role edits are outside the code baseline; authoring does not edit them.", "", "## Search", "", "Historical disposable CLI proof: `mips` misses `meeps` in Qt while Rust finds it; `networ` misses `networking` in Qt while both exact controls work. Rust's live fuzzy route and tests use same consonants/edit distance <=2; history commit `677ffb0ad24256e42c19aab3ca86a9d11db0d1e7` corroborates it. Current Qt core/adapter/host/CLI/Qt query routes all use a bound literal plan. See [caption observations](../../../../../artifacts/audits/rust-to-qt-2026-10-06/verification/caption-observations.json). Proposed explicit expansion is a narrow new contract, not wholesale Auto parity.", "", "## Intake", "", "The fake-downloader proof stores cleaned cues and title with caption-end duration only in Qt; Rust retains raw caption/metadata artifacts, selected track facts, creator/source duration and chapters. Qt's first sorted filename selects valid en-GB versus Rust en-US; this alone does not establish a regression. Selection/provenance requirements therefore target actual tag/kind and exact requested-language behavior. See [downloader observations](../../../../../artifacts/audits/rust-to-qt-2026-10-06/verification/downloader-observations.json). Cancellation findings in source resolve/import-youtube are source-only, not an orphan-process runtime observation.", "", "## Timing", "", "The inline fixture returns 10,000 ms in Qt and 15,500 ms in Rust for networking followed by a marker. That proves the connected following-tag convention and stripped Qt markup, not acoustic accuracy. The known-auto rolling fixture indexes a duplicated prefix in Qt and one prefix in Rust. The draft adds conservative negative controls and an explicitly conditional timing profile rather than treating Rust as a timing oracle.", "", "## Outputs", "", "Public audit CLI calls reject Qt search/list JSON and transcript JSON; Rust serializes corresponding data. Retained native Rust source connects chapters/copy/highlights; Qt has no chapter/link action and draws an unstyled excerpt despite carried match bounds. Those UI findings are source review; no new screenshot/accessibility/runtime observation is claimed. The Qt-free collections JSON discrepancy is likewise source-reviewed; existing desktop-enabled collections tests do not qualify that build.", "", "## Selected evidence inventory", "", "This preserves the original audit classifications, including intentional changes and partial capabilities; selection does not convert every row into a repair. Exact retained-source pointers and historical receipt labels follow. All future acceptance must use the implemented candidate, not these receipts.", "", "| Audit row | Classification / confidence | Rust retained source | Qt source | Historical receipt labels |", "| --- | --- | --- | --- | --- |"]


def source_refs(items):
    return "; ".join(f"[{x['path']}:{x['line']}](../../../../../{x['path']}#L{x['line']})" for x in items)


for feature in selected["features"]:
    lines.append(f"| {feature['id']} — {feature['feature']} | {feature['status']} / {feature['confidence']} | {source_refs(feature['rust_evidence'])} | {source_refs(feature['qt_evidence'])} | {'; '.join(feature['fresh_runtime_evidence']) or 'Source review only'} |")
lines += ["", "## Exclusions and limits", "", "The stronger adopted [collection contract](../../../../../docs/rfcs/amendments/chess-video-pilot-a01/specifications/youtube-collections-contract.md#verification) explicitly excludes courses/paywall scraping; no course-route task is created despite source absence in the inventory. Literal/default/native/separate-library changes have adopted evidence and remain intact. Dormant import_job/rewrite helpers and stub model providers are not working lost capabilities. The full audit covers operational/test/architecture areas; this pack selects meaningful caption repairs only and does not claim exhaustive runtime parity. Local draft validation exercises schemas, references and synthetic SQL/bytes, with no product changes, live service/model/native/private-data qualification.", ""]
write("sources/EVIDENCE.md","\n".join(lines))
print(json.dumps(dict(created_files=len(CREATED),original_input_fixtures=len(fixture_records),regression_cases=len(cases),synthetic_output_examples=9)))
