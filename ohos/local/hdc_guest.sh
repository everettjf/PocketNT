#!/usr/bin/env bash
# Implements the adb operations that scripts/test_device.sh uses on HarmonyOS. An app-native child runs one
# Windows program on a fresh kernel instance; hdc only transfers files and starts the ability.
set -euo pipefail
source "$OHOS_TEST_TOOLS/test_transport.sh"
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
            ": > $PNT_DIR/rootfs/t/bar.in"|"cd $PNT_DIR && : >rootfs/t/live_dpi.in"|"cd $PNT_DIR && : >rootfs/t/startscale.in"|\
            "rm -f $PNT_DIR/rootfs/t/crashes.txt")
                # The child creates and empties the requested input file before the guest kernel starts.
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
                pattern='^cmd\.exe /c C:\\t\\([a-zA-Z0-9_]+)\.cmd$'
                if ! [[ $program =~ $pattern ]]; then
                    echo "HarmonyOS adb stand-in: unsupported guest command: $cmd" >&2
                    exit 2
                fi
                name=${BASH_REMATCH[1]}
                settings=${settings//POCKETNT_INPUT=$PNT_DIR\/rootfs\/t\//POCKETNT_INPUT=}
                settings=${settings//POCKETNT_INPUT=rootfs\/t\//POCKETNT_INPUT=}
                settings=${settings//POCKETNT_CRASHES=$PNT_DIR\/rootfs\/t\//POCKETNT_CRASHES=}
                action=run
                if [[ ${OHOS_TEST_GPU:-0} == 1 ]]; then action=run-gpu; fi
                if [[ ${OHOS_TEST_TRACE:-0} == 1 ]]; then settings+=" POCKETNT_TEST_TRACE=1"; fi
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
        # Sending a directory creates it on the device; sending a file to a missing directory does not.
        if [[ $dest == "$OHOS_ROOT/t/" && ${files[0]} == tests/guest/*.cmd ]]; then
            stage=$OHOS_TEST_DIR/t
            mkdir -p "$stage"
            cp "${files[@]}" "$stage/"
            send "$stage" "${dest%/}"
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
