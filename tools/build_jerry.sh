#!/bin/sh
# Builds src/js/jerry/lib/libjerry-core.a (JerryScript 2.4.0 for the RP2040) and copies its headers.
# Needs: git, python3, cmake, arm-none-eabi-gcc, internet. Run once, then build SprigOS as usual.
#   tools/build_jerry.sh [heap_kb]      default 96 KB JS heap (bigger = bigger games, less RAM left for everything else)
set -e
HEAP=${1:-96}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=${TMPDIR:-/tmp}/sprigos_jerry
mkdir -p "$WORK" "$ROOT/src/js/jerry/lib" "$ROOT/src/js/jerry/include" && cd "$WORK"
[ -d jerryscript ] || git clone https://github.com/jerryscript-project/jerryscript.git
cd jerryscript && git checkout 8ba0d1b6ee5a065a42f3b306771ad8e3c0d819bc   # v2.4.0, same as the stock Sprig firmware
cat > "$WORK/toolchain.cmake" <<'TC'
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_ASM_COMPILER arm-none-eabi-gcc)
set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-m0plus -mthumb -ffunction-sections -fdata-sections -fno-common")
TC
python3 tools/build.py --toolchain="$WORK/toolchain.cmake" --builddir="$WORK/build" --mem-heap="$HEAP" --stack-limit=2 \
  --cmake-param=-DCMAKE_POLICY_VERSION_MINIMUM=3.5 --lto=OFF --error-messages=ON --jerry-cmdline=OFF --jerry-ext=OFF --jerry-math=OFF --jerry-port-default=OFF --clean --compile-flag=-Os --compile-flag=-Wno-error --compile-flag=-Wno-unterminated-string-initialization
cp "$WORK/build/lib/libjerry-core.a" "$ROOT/src/js/jerry/lib/"
cp jerry-core/include/*.h "$ROOT/src/js/jerry/include/"
echo "done: JerryScript heap ${HEAP} KB. Now rebuild SprigOS (cmake .. && make)."
