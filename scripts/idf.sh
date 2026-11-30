#!/bin/sh
# Runs idf.py from whatever ESP-IDF the active toolchain environment selected.
# CLion run configs inherit the ESP-IDF toolchain env (activate_idf_*.sh),
# so IDF_PATH and the matching Python venv are already set here.
if [ -z "$IDF_PATH" ]; then
    echo "idf.sh: IDF_PATH is not set - is the ESP-IDF toolchain environment active?" >&2
    exit 1
fi
exec python3 "$IDF_PATH/tools/idf.py" "$@"
