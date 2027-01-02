#!/usr/bin/env bash
# Implements the adb operations that scripts/test_device.sh uses on HarmonyOS. An app-native child runs one
# Windows program on a fresh kernel instance; hdc only transfers files and starts the ability.
set -euo pipefail
source "$OHOS_TEST_TOOLS/test_transport.sh"

send_test_files() {
    # test_device.sh pushes the guest programs before it runs any of them. Send that directory in one HDC transfer.
    if [[ -d $OHOS_TEST_DIR/t && ! -e $OHOS_TEST_DIR/test-files-sent ]]; then
        send "$OHOS_TEST_DIR/t" "$OHOS_ROOT/t"
        touch "$OHOS_TEST_DIR/test-files-sent"
    fi
}

what=$1
shift
case $what in
    shell)
        cmd=$*
        case $cmd in
            "uname -m") echo aarch64 ;;
            "getprop ro.hardware.egl") ;;
            "mkdir -p $PNT_DIR/rootfs/t"|"TZ=UTC touch -t 202601150000 $PNT_DIR/rootfs/t/_helper.cmd") ;;
            ": > $PNT_DIR/rootfs/t/net.in"|": > $PNT_DIR/rootfs/t/pad.in"|": > $PNT_DIR/rootfs/t/keypoll.in"|\
            ": > $PNT_DIR/rootfs/t/bar.in"|": > $PNT_DIR/rootfs/t/bartip.in"|": > $PNT_DIR/rootfs/t/turn.in"|\
            ": > $PNT_DIR/rootfs/t/wallpaper.in"|"cd $PNT_DIR && : >rootfs/t/live_dpi.in"|"cd $PNT_DIR && : >rootfs/t/startscale.in"|\
            "rm -f $PNT_DIR/rootfs/t/crashes.txt")
                # The child creates and empties the requested input file before the guest kernel starts.
                ;;
            "mkdir -p $PNT_DIR/rootfs/t/limits && cd $PNT_DIR/rootfs/t/limits && echo "*)
                limits=${cmd#*" && echo "}
                pattern="^'([0-9]+ [0-9]+)' >cpu[.]max && echo ([0-9]+) >memory[.]max && echo ([0-9]+) >memory[.]current$"
                if ! [[ $limits =~ $pattern ]]; then
                    echo 'HarmonyOS adb stand-in: unsupported cgroup fixture' >&2
                    exit 2
                fi
                stage=$OHOS_TEST_DIR/limits
                if [[ ! -d $stage ]]; then
                    send_test_files
                    mkdir -p "$stage"
                    printf '%s\n' "${BASH_REMATCH[1]}" >"$stage/cpu.max"
                    printf '%s\n' "${BASH_REMATCH[2]}" >"$stage/memory.max"
                    printf '%s\n' "${BASH_REMATCH[3]}" >"$stage/memory.current"
                    send "$stage" "$OHOS_ROOT/t/limits"
                fi
                ;;
            "cp $PNT_DIR/rootfs/Windows/System32/pntshell.exe $PNT_DIR/rootfs/Windows/SysWOW64/")
                send build/guest/pntshell.exe "$OHOS_ROOT/Windows/SysWOW64/pntshell.exe"
                ;;
            "cd $PNT_DIR && TZ="*)
                rest=${cmd#"cd $PNT_DIR && "}
                settings=${rest%% timeout *}
                program=${rest#* timeout 120 ./pocketnt --root rootfs }
                program=${program%% 2>&1*}
                program=${program//\\\\/\\}
                pattern='^[[:blank:]]*cmd\.exe /c C:\\t\\([a-zA-Z0-9_]+)\.cmd$'
                if ! [[ $program =~ $pattern ]]; then
                    echo "HarmonyOS adb stand-in: unsupported guest command: $cmd" >&2
                    exit 2
                fi
                name=${BASH_REMATCH[1]}
                settings=${settings//POCKETNT_INPUT=$PNT_DIR\/rootfs\/t\//POCKETNT_INPUT=}
                settings=${settings//POCKETNT_INPUT=rootfs\/t\//POCKETNT_INPUT=}
                settings=${settings//POCKETNT_CRASHES=$PNT_DIR\/rootfs\/t\//POCKETNT_CRASHES=}
                settings=${settings//POCKETNT_CGROUP=$PNT_DIR\/rootfs\/t\//POCKETNT_CGROUP=}
                action=run
                if [[ ${OHOS_TEST_GPU:-0} == 1 ]]; then action=run-gpu; fi
                if [[ " $settings " == *' POCKETNT_GPU_LACKS=transcode '* ]]; then
                    settings=${settings/ POCKETNT_GPU_LACKS=transcode/}
                    if [[ $action == run-gpu ]]; then action=gpu-no-transcode; fi
                fi
                if [[ ${OHOS_TEST_TRACE:-0} == 1 ]]; then settings+=" POCKETNT_TEST_TRACE=1"; fi
                send_test_files
                request "$action" "$name" "$(tr ' ' '\t' <<<"$settings")" 130
                ;;
            *) echo "HarmonyOS adb stand-in: unsupported shell command: $cmd" >&2; exit 2 ;;
        esac
        ;;
    push)
        [[ ${1:-} = -q ]] && shift
        files=("$@")
        to=${files[-1]}
        unset 'files[-1]'
        case $to in
            "$PNT_DIR"/rootfs/*) dest=$OHOS_ROOT/${to#"$PNT_DIR"/rootfs/} ;;
            *) echo "HarmonyOS adb stand-in: unsupported push target: $to" >&2; exit 2 ;;
        esac
        if [[ $dest == "$OHOS_ROOT/t/" ]]; then
            stage=$OHOS_TEST_DIR/t
            mkdir -p "$stage"
            cp "${files[@]}" "$stage/"
        elif [[ $dest == */ ]]; then
            for f in "${files[@]}"; do
                send "$f" "$dest${f##*/}"
            done
        else
            send "${files[0]}" "$dest"
        fi
        ;;
    *) echo "HarmonyOS adb stand-in: unsupported adb command: $what" >&2; exit 2 ;;
esac
