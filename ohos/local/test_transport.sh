# Transport shared by ohos/test_device.sh and its adb stand-in.
base=data/storage/el2/base/haps/entry/files/pocketnt

hdc() {
    command hdc -t "$OHOS_DEVICE" "$@"
}

send() {
    local result
    result=$(hdc file send -b "$OHOS_BUNDLE" "$1" "$2") || { echo "$result" >&2; return 2; }
    if [[ "$result" != *"Transfer finish"* ]]; then
        echo "hdc could not send $1: $result" >&2
        return 2
    fi
}

start_ability() {
    local started
    started=$(hdc shell "aa start -b $OHOS_BUNDLE -a EntryAbility $*") || { echo "$started" >&2; return 2; }
    if [[ "$started" != *"start ability successfully"* ]]; then
        echo "Could not start the HarmonyOS test app: $started" >&2
        return 2
    fi
}

request() {
    local action=$1 name=$2 settings=$3 deadline=$((SECONDS + $4))
    local id=pnt-$(date +%s)-$BASHPID
    local input=$OHOS_TEST_DIR/$id.request output=$OHOS_TEST_DIR/$id.out
    printf '%s\n%s\n%s\n' "$action" "$name" "$settings" >"$input"
    send "$input" "$base/$id.request"
    start_ability "--ps pntTestFile $id.request"
    while ((SECONDS < deadline)); do
        sleep 1
        rm -f "$output.download"
        hdc file recv -b "$OHOS_BUNDLE" "$base/test/$id.out" "$output.download" >/dev/null 2>&1 || true
        [[ -s "$output.download" ]] || continue
        mv "$output.download" "$output"
        if grep -q '^\[test error\]' "$output"; then
            cat "$output" >&2
            return 2
        fi
        if [[ $action == cancel ]] && grep -q '^\[test child stopped\]$' "$output"; then
            return 0
        fi
        if [[ $action != cancel ]] && tail -n 1 "$output" | grep -q '^\[exit [0-9][0-9]*\]$'; then
            if [[ $action == run-gpu || $action == gpu-no-transcode || ( $action == run && ${OHOS_TEST_TRACE:-0} == 1 ) ]]; then
                hdc file recv -b "$OHOS_BUNDLE" "$base/test/$id.log" "$OHOS_TEST_DIR/$id.log" >/dev/null 2>&1 || true
            fi
            cat "$output"
            return 0
        fi
    done
    echo "HarmonyOS $action ${name:-fixture} did not report completion." >&2
    echo "Request and any partial output: $input and $output" >&2
    if [[ $action == run || $action == run-gpu || $action == gpu-no-transcode ]] && request cancel "$id" '' 12; then
        [[ ${OHOS_UPDATE_EXPECTED:-0} != 1 ]] || return 2
        if [[ -s $output ]]; then cat "$output"; fi
        printf '\n[test timeout] %s\n' "$name"
        return 0
    fi
    return 2
}
