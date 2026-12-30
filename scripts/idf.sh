#!/bin/sh
# Runs idf.py with exactly the ESP-IDF install and Python that CLion's "ESP-IDF" toolchain uses,
# whatever the calling shell has active (PlatformIO's IDF_PATH, another venv, ...).
#
# Why: idf.py records the Python interpreter in build/CMakeCache.txt and demands an
# `idf.py fullclean` as soon as a later run uses a different one. A fullclean wipes CLion's
# CMake model (and the generated *.generated.hpp headers) too, so every caller (CLion run
# configs, terminals, Claude) must go through this single entry point.
#
# Usage:   scripts/idf.sh build | flash | monitor | ...   (run from the project dir)
# Switch IDF: IDF_ACTIVATE=~/.espressif/tools/activate_idf_vX.Y.sh scripts/idf.sh ...
#   Keep it in sync with CLion > Settings > Build > Toolchains > ESP-IDF > Environment file.

IDF_ACTIVATE="${IDF_ACTIVATE:-$HOME/.espressif/tools/activate_idf_v6.1.1.sh}"
if [ ! -f "$IDF_ACTIVATE" ]; then
    echo "idf.sh: ESP-IDF activation script not found: $IDF_ACTIVATE" >&2
    exit 1
fi

# Drop anything inherited that could shadow the toolchain environment.
unset IDF_PATH IDF_PYTHON_ENV_PATH VIRTUAL_ENV PYTHONHOME PYTHONPATH

# Sourced inside a function so the activation script does not see this script's arguments.
activate_idf() { . "$IDF_ACTIVATE" >/dev/null; }
activate_idf || { echo "idf.sh: sourcing $IDF_ACTIVATE failed" >&2; exit 1; }

PY="$IDF_PYTHON_ENV_PATH/bin/python"
if [ -z "$IDF_PATH" ] || [ ! -x "$PY" ]; then
    echo "idf.sh: $IDF_ACTIVATE did not set up IDF_PATH / IDF_PYTHON_ENV_PATH" >&2
    exit 1
fi

# Locate the build dir the same way idf.py does (-C/--project-dir, -B/--build-dir).
project_dir="."
build_dir=""
prev=""
for arg in "$@"; do
    case "$prev" in
        -C|--project-dir) project_dir="$arg" ;;
        -B|--build-dir) build_dir="$arg" ;;
    esac
    case "$arg" in
        --project-dir=*) project_dir="${arg#*=}" ;;
        --build-dir=*) build_dir="${arg#*=}" ;;
    esac
    prev="$arg"
done
[ -n "$build_dir" ] || build_dir="$project_dir/build"
cache="$build_dir/CMakeCache.txt"

if [ -f "$cache" ]; then
    # A build dir configured by a different ESP-IDF install really needs a fullclean,
    # but that should be a deliberate decision, not a side effect of the wrong shell.
    configured_idf=$(sed -n 's/^CMAKE_TOOLCHAIN_FILE:[A-Z]*=\(.*\)\/tools\/cmake\/toolchain-.*/\1/p' "$cache")
    if [ -n "$configured_idf" ] && [ "$configured_idf" != "$IDF_PATH" ]; then
        echo "idf.sh: $build_dir was configured with ESP-IDF at $configured_idf," >&2
        echo "        but $IDF_ACTIVATE selects $IDF_PATH." >&2
        echo "        Point IDF_ACTIVATE at the matching install, or fullclean on purpose." >&2
        exit 1
    fi

    # A different recorded Python (e.g. a venv from an older shell) is harmless for the build;
    # drop the entry so idf.py re-records ours instead of demanding a fullclean.
    configured_py=$(sed -n 's/^PYTHON:[A-Z]*=//p' "$cache")
    if [ -n "$configured_py" ] && [ "$configured_py" != "$PY" ]; then
        echo "idf.sh: re-recording Python in $cache ($configured_py -> $PY)" >&2
        grep -v '^PYTHON:[A-Z]*=' "$cache" > "$cache.tmp" && mv "$cache.tmp" "$cache"
    fi
fi

exec "$PY" "$IDF_PATH/tools/idf.py" "$@"
