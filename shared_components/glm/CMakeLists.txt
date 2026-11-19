# Header-only wrapper around upstream GLM (https://github.com/g-truc/glm).
# Sources live in the "upstream" git submodule, pinned to a release tag.
# Upstream's own CMakeLists is not an ESP-IDF component, so only its headers are used here.
# Include as <glm/glm.hpp>, <glm/gtc/quaternion.hpp>, ...

idf_component_register(
        INCLUDE_DIRS "upstream"
)
