# clipper2

ESP-IDF wrapper around [Clipper2](https://github.com/PolyClipping/Clipper2), a polygon clipping and offsetting library.
Include it as `<clipper2/clipper.h>`.

The upstream sources live in the `upstream` git submodule, pinned to a release tag (currently `Clipper2_3.0.0`).
`.gitmodules` has no `branch =` entry, so the submodule stays on that exact commit until it is moved on purpose.

## Updating to a newer release

From the repository root:

```bash
cd flight_controller/components/clipper2/upstream
git fetch --tags && git checkout Clipper2_<new-version>
cd - && git add flight_controller/components/clipper2/upstream
```

Then update `version` in `idf_component.yml` to match.
