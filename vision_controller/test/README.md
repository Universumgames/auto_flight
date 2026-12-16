# Native unit tests

This directory holds the native (host-machine) GoogleTest suite for `vision_controller` and the
`shared_components` it pulls in. It is set up exactly like `flight_controller/test` (see
`flight_controller/test/README.md` for the background): the same component sources are compiled
against `cmake/idf_compat.cmake`, a small mock of `idf_component_register()`, so no ESP-IDF
toolchain is needed.

## Running

```sh
make test_vision_controller        # from the repo root
```

or by hand:

```sh
cd vision_controller
cmake -S . -B build_native -DCMAKE_BUILD_TYPE=Debug
cmake --build build_native -j
./build_native/vision_controller_test
```

If an ESP-IDF environment is active (`ESP_IDF_VERSION` set, e.g. in CLion's ESP-IDF profile), add
`-DVC_NATIVE_TESTS=ON` to force the native build. The `vision_controller_test` job in
`.gitlab-ci.yml` runs `make test_vision_controller`. `build_native/` is gitignored.

To run a subset of tests, pass a GoogleTest filter:
`./build_native/vision_controller_test --gtest_filter='GroundIntersectionBoundingBox*'`.

## Layout

- `camera/` - `GroundIntersectionBoundingBox` (ground footprint of the camera image)
- `test.cpp` - the GoogleTest `main()`
- `visualization/` - not tests: an interactive 3D viewer for the ground footprint (see below)

New test files go in a matching subfolder (or a new one) named `<thing>_test.cpp`;
`CMakeLists.txt` globs `test/**/*.cpp` recursively (except `visualization/`), so no CMake changes
are needed. Only a component's `NATIVE_BUILD` branch is linked into this suite: `camera` registers
just `GroundIntersectionBoundingBox.cpp` natively, `Camera.cpp`, `cnn` and `scanner_controller`
are ESP-only.

## Ground footprint visualizer

```sh
cd vision_controller
cmake --build build_native -j        # builds libvision_controller_viz next to the tests
python3 test/visualization/visualize_ground_intersection.py
```

Needs `numpy` and `matplotlib`. Sliders set mount tilt, diagonal FOV, height, heading, roll, pitch
and max distance; the view shows the camera with the plane's axes, the four corner rays, the ground
quad and a table with each corner in metres and lat/lon. Rays clamped to the max distance are drawn
red and dashed. The corners come from the real C++ code (via `visualization/ground_intersection_viz.cpp`
and ctypes), so the picture always matches the firmware. `--help` lists the start values (image
size, plane position, ...), `--snapshot out.png` saves an image instead of opening a window.
