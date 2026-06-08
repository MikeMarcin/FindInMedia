#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
INFO_PLIST="${ROOT_DIR}/apps/desktop/macos/Info.plist"

DRY_RUN=0
YES=0
QUIT_APP=0
INCLUDE_REPO_DATA=0

usage() {
    cat <<EOF
Usage: tools/reset-app-state.sh [options]

Delete Find in Media cached data and settings so the next launch behaves like a
fresh install.

Options:
  --dry-run            Print what would be deleted without changing anything.
  --yes                Do not prompt before deleting state.
  --quit-app           Ask Find in Media to quit before deleting state.
  --include-repo-data  Also remove .fim-data in this checkout if it exists.
  -h, --help           Show this help.

This removes the default app data directory, SQLite database, imported
artifacts, local-LLM training outputs, user defaults, app caches, WebKit/HTTP
storage, saved window state, and sandbox container state.

macOS privacy approvals, browser login state outside the app container, and
model files outside the app data directory are owned by the OS or user-selected
paths and are not reset by this script.
EOF
}

fail() {
    printf 'error: %s\n' "$*" >&2
    exit 1
}

log() {
    printf '==> %s\n' "$*"
}

plist_value() {
    /usr/libexec/PlistBuddy -c "Print :$1" "${INFO_PLIST}"
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        --yes)
            YES=1
            shift
            ;;
        --quit-app)
            QUIT_APP=1
            shift
            ;;
        --include-repo-data)
            INCLUDE_REPO_DATA=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            fail "Unknown option: $1"
            ;;
    esac
done

[[ -f "${INFO_PLIST}" ]] || fail "Info.plist not found: ${INFO_PLIST}"

BUNDLE_ID="$(plist_value CFBundleIdentifier)"
APP_EXECUTABLE="$(plist_value CFBundleExecutable)"
APP_DISPLAY_NAME="$(plist_value CFBundleName)"
[[ -n "${BUNDLE_ID}" ]] || fail "Could not read CFBundleIdentifier from ${INFO_PLIST}"
[[ -n "${APP_EXECUTABLE}" ]] || fail "Could not read CFBundleExecutable from ${INFO_PLIST}"
[[ -n "${APP_DISPLAY_NAME}" ]] || APP_DISPLAY_NAME="${APP_EXECUTABLE}"

PROCESS_NAMES=("${APP_EXECUTABLE}" "findinmedia-desktop")
STATE_IDENTIFIERS=(
    "${BUNDLE_ID}"
    "${APP_EXECUTABLE}"
    "findinmedia-desktop"
    "com.findinmedia.findinmedia"
)
DEFAULTS_DOMAINS=(
    "${BUNDLE_ID}"
    "${APP_EXECUTABLE}"
    "findinmedia-desktop"
    "com.findinmedia.findinmedia"
)

running_pids() {
    local name

    for name in "${PROCESS_NAMES[@]}"; do
        pgrep -x "${name}" 2>/dev/null || true
    done | sort -u
}

wait_for_app_exit() {
    local attempt

    for attempt in {1..40}; do
        if [[ -z "$(running_pids)" ]]; then
            return 0
        fi
        sleep 0.25
    done

    return 1
}

quit_app_if_needed() {
    local name
    local pids
    pids="$(running_pids)"
    [[ -n "${pids}" ]] || return 0

    if [[ "${DRY_RUN}" == "1" ]]; then
        log "would require ${APP_DISPLAY_NAME} to quit; running pid(s): ${pids//$'\n'/, }"
        return 0
    fi

    if [[ "${QUIT_APP}" != "1" ]]; then
        fail "${APP_DISPLAY_NAME} is running with pid(s): ${pids//$'\n'/, }. Quit it first or pass --quit-app."
    fi

    log "quitting ${APP_DISPLAY_NAME}"
    osascript -e "tell application \"${APP_DISPLAY_NAME}\" to quit" >/dev/null 2>&1 || true
    osascript -e "tell application \"${APP_EXECUTABLE}\" to quit" >/dev/null 2>&1 || true

    if ! wait_for_app_exit; then
        log "${APP_DISPLAY_NAME} did not quit; terminating remaining process(es)"
        for name in "${PROCESS_NAMES[@]}"; do
            pkill -x "${name}" 2>/dev/null || true
        done
        wait_for_app_exit || fail "Could not stop ${APP_DISPLAY_NAME}; reset aborted."
    fi
}

confirm_reset() {
    if [[ "${DRY_RUN}" == "1" || "${YES}" == "1" ]]; then
        return 0
    fi

    if [[ ! -t 0 ]]; then
        fail "Refusing to delete state without a TTY prompt. Re-run with --yes."
    fi

    printf 'Delete cached data and settings for %s (%s)? [y/N] ' "${APP_DISPLAY_NAME}" "${BUNDLE_ID}"
    local answer
    read -r answer

    case "${answer}" in
        y|Y|yes|YES)
            ;;
        *)
            fail "Reset cancelled."
            ;;
    esac
}

remove_path() {
    local path="$1"

    if [[ ! -e "${path}" && ! -L "${path}" ]]; then
        return 0
    fi

    if [[ "${DRY_RUN}" == "1" ]]; then
        log "would remove ${path}"
    else
        log "removing ${path}"
        rm -rf -- "${path}"
    fi
}

remove_matching_files() {
    local directory="$1"
    local name_pattern="$2"

    [[ -d "${directory}" ]] || return 0

    while IFS= read -r -d '' path; do
        remove_path "${path}"
    done < <(find "${directory}" -maxdepth 1 -name "${name_pattern}" -print0)
}

delete_defaults_domain() {
    local domain

    if [[ "${DRY_RUN}" == "1" ]]; then
        for domain in "${DEFAULTS_DOMAINS[@]}"; do
            if defaults read "${domain}" >/dev/null 2>&1; then
                log "would delete defaults domain ${domain}"
            fi
        done
        return 0
    fi

    for domain in "${DEFAULTS_DOMAINS[@]}"; do
        if defaults read "${domain}" >/dev/null 2>&1; then
            log "deleting defaults domain ${domain}"
            defaults delete "${domain}" >/dev/null 2>&1 || true
        fi
    done
}

main() {
    local home="${HOME}"
    local identifier
    local preferences_dir="${home}/Library/Preferences"

    confirm_reset
    quit_app_if_needed

    delete_defaults_domain

    for identifier in "${STATE_IDENTIFIERS[@]}"; do
        remove_path "${home}/Library/Application Support/${identifier}"
        remove_path "${home}/Library/Caches/${identifier}"
        remove_path "${home}/Library/HTTPStorages/${identifier}"
        remove_path "${home}/Library/HTTPStorages/${identifier}.binarycookies"
        remove_path "${home}/Library/Saved Application State/${identifier}.savedState"
        remove_path "${home}/Library/WebKit/${identifier}"
        remove_path "${home}/Library/Logs/${identifier}"
        remove_path "${preferences_dir}/${identifier}.plist"
        remove_matching_files "${preferences_dir}/ByHost" "${identifier}.*.plist"
        remove_path "${home}/Library/Containers/${identifier}"
        remove_path "${home}/Library/Group Containers/${identifier}"
    done

    if [[ "${INCLUDE_REPO_DATA}" == "1" ]]; then
        remove_path "${ROOT_DIR}/.fim-data"
    fi

    if [[ "${DRY_RUN}" != "1" ]]; then
        killall cfprefsd >/dev/null 2>&1 || true
        log "reset complete"
        log "next launch will create fresh app data and settings"
    else
        log "dry run complete"
    fi
}

main "$@"
