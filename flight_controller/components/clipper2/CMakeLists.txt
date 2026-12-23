# Wrapper around upstream Clipper2 (https://github.com/PolyClipping/Clipper2).
# Sources live in the "upstream" git submodule, pinned to a release tag.
# Upstream's own CMakeLists is not an ESP-IDF component, so the library sources are listed here.
# Include as <clipper2/clipper.h>

set(CLIPPER2_DIR "upstream/CPP/Clipper2Lib")

idf_component_register(
        SRCS "${CLIPPER2_DIR}/src/clipper.engine.cpp"
             "${CLIPPER2_DIR}/src/clipper.offset.cpp"
             "${CLIPPER2_DIR}/src/clipper.rectclip.cpp"
        INCLUDE_DIRS "${CLIPPER2_DIR}/include"
)
