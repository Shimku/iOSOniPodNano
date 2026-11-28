#!/bin/bash
# Linker wrapper translating modern clang driver flags for open-source ld64
# (built into build/ld64/bin/arm-apple-darwin11-ld via n31/tools/build_ld64.sh).
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/../.." && pwd)"

if [ -n "${N31_LD_BIN:-}" ] && [ -x "${N31_LD_BIN}" ]; then
    LD_BIN="${N31_LD_BIN}"
elif [ -x "${REPO}/build/ld64/bin/arm-apple-darwin11-ld" ]; then
    LD_BIN="${REPO}/build/ld64/bin/arm-apple-darwin11-ld"
else
    echo "ERROR: armv6/armv7 ld64 not built. Run './start deps' or 'bash n31/tools/build_ld64.sh'." >&2
    exit 1
fi

ARGS=()
while [ $# -gt 0 ]; do
    case "$1" in
        -platform_version)
            # -platform_version ios <min> <sdk> -> -ios_version_min <min>
            ARGS+=("-ios_version_min" "$3")
            shift 4
            ;;
        -mllvm|-lto_library)
            shift 2
            ;;
        -new_linker|-ld_classic|-dynamic)
            shift
            ;;
        *)
            ARGS+=("$1")
            shift
            ;;
    esac
done
exec "$LD_BIN" "${ARGS[@]}"
