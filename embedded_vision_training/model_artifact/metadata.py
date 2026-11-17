from __future__ import annotations

import json
from dataclasses import asdict, dataclass, field, replace
from pathlib import Path
from typing import Any


@dataclass(frozen=True)
class ModelMetadata:
    """
    Everything needed to use a trained model, stored as <name>.json next to it.
    Plain json, so any python3 (e.g. the C export run by CMake) can read it without the venv.
    name: model name
    labels: class names in output order
    image_size: width == height of the input image
    channels: color channels of the input image
    input_range: value range of the input pixels before quantization, the model rescales them itself
    files: model files by kind ("keras", "tflite", "history"), relative to the directory of the json file
    architecture: name of the architecture the model was built with
    created: ISO timestamp of the training run
    config: full experiment config of the training run
    split: settings and manifest of the dataset split the model was trained on
    history: per-epoch training metrics, e.g. {"loss": [...], "val_accuracy": [...]}
    """
    name: str
    labels: list[str]
    image_size: int
    channels: int
    input_range: tuple[float, float] = (0.0, 255.0)
    files: dict[str, str] = field(default_factory=dict)
    architecture: str | None = None
    created: str | None = None
    config: dict[str, Any] = field(default_factory=dict)
    split: dict[str, Any] = field(default_factory=dict)
    history: dict[str, list[float]] = field(default_factory=dict)

    def file(self, kind: str, base_dir: Path) -> Path | None:
        """
        Absolute path of a model file, None if the metadata doesn't list it
        base_dir: directory of the json file
        """
        return base_dir / self.files[kind] if kind in self.files else None

    def with_file(self, kind: str, path: Path, base_dir: Path) -> ModelMetadata:
        """
        Copy listing path as file of the given kind, stored relative to base_dir
        """
        return replace(self, files={**self.files, kind: path.relative_to(base_dir).as_posix()})

    def save(self, path: Path) -> Path:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(asdict(self), indent=2))
        return path

    @classmethod
    def load(cls, path: Path) -> ModelMetadata:
        data = json.loads(path.read_text())
        data["input_range"] = tuple(data.get("input_range", (0.0, 255.0)))
        # written before the name was stored
        data.setdefault("name", path.stem)
        return cls(**data)
