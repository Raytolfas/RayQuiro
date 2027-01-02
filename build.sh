#!/usr/bin/env bash
set -e

CXX=""
CC=""
if command -v clang++ >/dev/null 2>&1; then CXX=clang++; fi
if [ -z "$CXX" ] && command -v g++ >/dev/null 2>&1; then CXX=g++; fi
if [ -z "$CXX" ]; then echo 'Error: no C++ compiler found.' >&2; exit 1; fi
if command -v clang >/dev/null 2>&1; then CC=clang; fi
if [ -z "$CC" ] && command -v gcc >/dev/null 2>&1; then CC=gcc; fi
if [ -z "$CC" ]; then echo 'Error: no C compiler found.' >&2; exit 1; fi

OS=$(uname -s)
COMMON_CXX_FLAGS='-O2 -DNDEBUG -fvisibility=hidden -ffunction-sections -fdata-sections -fno-ident -std=c++17'
if [ "$OS" = Darwin ]; then
    LINK_FLAGS='-Wl,-dead_strip'
    RAYLIB_C_FLAGS='-DPLATFORM_DESKTOP_GLFW -DGRAPHICS_API_OPENGL_33 -Wno-missing-braces -Wno-deprecated-declarations -fno-strict-aliasing -std=c99 -O2 -fPIC -Ithird_party/raylib/src -Ithird_party/raylib/src/external/glfw/include -DNDEBUG -fvisibility=hidden -fno-ident'
else
    LINK_FLAGS='-Wl,--gc-sections'
    RAYLIB_C_FLAGS='-D_GNU_SOURCE -D_GLFW_X11 -DPLATFORM_DESKTOP_GLFW -DGRAPHICS_API_OPENGL_33 -Wno-missing-braces -fno-strict-aliasing -std=c99 -O2 -fPIC -Ithird_party/raylib/src -Ithird_party/raylib/src/external/glfw/include -DNDEBUG -fvisibility=hidden -fno-ident'
fi

RAYLIB_SOURCES=(
    third_party/raylib/src/rcore.c
    third_party/raylib/src/rshapes.c
    third_party/raylib/src/rtextures.c
    third_party/raylib/src/rtext.c
    third_party/raylib/src/rmodels.c
    third_party/raylib/src/raudio.c
    third_party/raylib/src/utils.c
    third_party/raylib/src/rglfw.c
)

CACHE_DIR=".cache/raylib-5.5-$(basename "$CC")-$OS"
mkdir -p "$CACHE_DIR"
RAYLIB_OBJECTS=()
for SRC in "${RAYLIB_SOURCES[@]}"; do
    BASE=$(basename "${SRC%.c}")
    OBJ="$CACHE_DIR/$BASE.o"
    RAYLIB_OBJECTS+=("$OBJ")
    if [ -f "$OBJ" ] && [ "$OBJ" -nt "$SRC" ]; then
        continue
    fi
    if [ "$OS" = Darwin ] && [ "$BASE" = "rglfw" ]; then
        $CC $RAYLIB_C_FLAGS -x objective-c -c "$SRC" -o "$OBJ"
    else
        $CC $RAYLIB_C_FLAGS -c "$SRC" -o "$OBJ"
    fi
done

MODULE_SOURCES=(
    src/modules/web_module.cpp
    src/modules/app_module.cpp
    src/modules/ui_module.cpp
    src/modules/engine_module.cpp
)

if [ "$OS" = Linux ]; then
    PLAT_LIBS='-lGL -lX11 -lXrandr -lXinerama -lXi -lXcursor -lpthread -lm -ldl'
    OUTPUT=rqio
    CORE_OUTPUT=rqio_core.so
elif [ "$OS" = Darwin ]; then
    PLAT_LIBS='-framework OpenGL -framework Cocoa -framework IOKit -framework CoreFoundation -framework CoreVideo -pthread -lm'
    OUTPUT=rqio
    CORE_OUTPUT=rqio_core.dylib
else
    echo "Unsupported OS: $OS" >&2; exit 1
fi

echo "Building rqio for $OS using $CXX..."

$CXX $COMMON_CXX_FLAGS $LINK_FLAGS \
    -Iinclude/rayquiro -Ithird_party/raylib/src \
    src/main.cpp "${MODULE_SOURCES[@]}" "${RAYLIB_OBJECTS[@]}" \
    $PLAT_LIBS -o "$OUTPUT"

echo "Built $OUTPUT"
if [ "$OS" = Darwin ]; then
    command -v strip >/dev/null 2>&1 && strip -x "$OUTPUT" 2>/dev/null || true
else
    command -v strip >/dev/null 2>&1 && strip "$OUTPUT" 2>/dev/null || true
fi

echo "Building $CORE_OUTPUT..."
$CXX $COMMON_CXX_FLAGS $LINK_FLAGS -shared -fPIC \
    -Iinclude/rayquiro -Ithird_party/raylib/src \
    src/rqio_core.cpp "${MODULE_SOURCES[@]}" "${RAYLIB_OBJECTS[@]}" \
    $PLAT_LIBS -o "$CORE_OUTPUT"

echo "Built $CORE_OUTPUT"
if [ "$OS" = Darwin ]; then
    command -v strip >/dev/null 2>&1 && strip -x "$CORE_OUTPUT" 2>/dev/null || true
else
    command -v strip >/dev/null 2>&1 && strip "$CORE_OUTPUT" 2>/dev/null || true
fi

if [ "$OS" = Darwin ]; then
    LITE_LIBS='-pthread -lm'
    MOD_EXT='.dylib'
    WEB_LIBS='-pthread'
else
    LITE_LIBS='-lpthread -lm -ldl'
    MOD_EXT='.so'
    WEB_LIBS='-lpthread'
fi

echo "Building rqio-lite..."
$CXX $COMMON_CXX_FLAGS $LINK_FLAGS \
    -DRQIO_LITE -Iinclude/rayquiro \
    src/main.cpp $LITE_LIBS -o rqio-lite
echo "Built rqio-lite"
if [ "$OS" = Darwin ]; then
    command -v strip >/dev/null 2>&1 && strip -x rqio-lite 2>/dev/null || true
else
    command -v strip >/dev/null 2>&1 && strip rqio-lite 2>/dev/null || true
fi

mkdir -p modules
for MOD_NAME in web app ui engine; do
    MOD_SRC="src/modules/${MOD_NAME}_module.cpp"
    MOD_OUT="modules/${MOD_NAME}${MOD_EXT}"
    echo "Building $MOD_OUT..."
    if [ "$MOD_NAME" = "web" ]; then
        $CXX $COMMON_CXX_FLAGS $LINK_FLAGS -shared -fPIC \
            -DRQIO_STANDALONE_MODULE -Iinclude/rayquiro \
            "$MOD_SRC" $WEB_LIBS -o "$MOD_OUT"
    else
        $CXX $COMMON_CXX_FLAGS $LINK_FLAGS -shared -fPIC \
            -DRQIO_STANDALONE_MODULE -Iinclude/rayquiro -Ithird_party/raylib/src \
            "$MOD_SRC" "${RAYLIB_OBJECTS[@]}" $PLAT_LIBS -o "$MOD_OUT"
    fi
    if [ "$OS" = Darwin ]; then
        command -v strip >/dev/null 2>&1 && strip -x "$MOD_OUT" 2>/dev/null || true
    else
        command -v strip >/dev/null 2>&1 && strip "$MOD_OUT" 2>/dev/null || true
    fi
    echo "Built $MOD_OUT"
done

rm -rf "$CACHE_DIR"
rmdir .cache 2>/dev/null || true
echo "Done."
