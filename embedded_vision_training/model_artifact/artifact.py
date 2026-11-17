from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

from model_artifact.metadata import ModelMetadata
from model_artifact.tflite import TFLiteModel

SUFFIXES = (".keras", ".tflite", ".history.csv", ".json")


@dataclass(frozen=True)
class ModelArtifact:
    """
    The files of one model, the only place that knows how they are named:
        <directory>/<name>.json         ModelMetadata: labels, input shape, ... and the paths of the other files
        <directory>/<name>.keras        trained float model
        <directory>/<name>.tflite       int8 quantized model
        <directory>/<name>.history.csv  per-epoch training metrics
    Readers take the model files from the metadata, the names below are where new files are written.
    """
    name: str
    directory: Path

    @classmethod
    def from_path(cls, path: Path) -> ModelArtifact:
        """
        Artifact of any of its files, e.g. models/x.json -> ModelArtifact("x", models/)
        """
        for suffix in SUFFIXES:
            if path.name.endswith(suffix):
                return cls(path.name[:-len(suffix)], path.parent)
        return cls(path.name, path.parent)

    @property
    def keras_path(self) -> Path:
        return self.directory / f"{self.name}.keras"

    @property
    def tflite_path(self) -> Path:
        return self.directory / f"{self.name}.tflite"

    @property
    def metadata_path(self) -> Path:
        return self.directory / f"{self.name}.json"

    @property
    def history_path(self) -> Path:
        return self.directory / f"{self.name}.history.csv"

    def metadata(self) -> ModelMetadata:
        if not self.metadata_path.is_file():
            raise FileNotFoundError(f"{self.metadata_path} not found, train the model first")
        return ModelMetadata.load(self.metadata_path)

    def labels(self) -> list[str]:
        """
        Class names in output order
        """
        return self.metadata().labels

    def file(self, kind: str) -> Path:
        """
        Path of a model file ("keras", "tflite", ...) as listed in the metadata
        """
        path = self.metadata().file(kind, self.directory)
        if path is None:
            raise FileNotFoundError(f"{self.metadata_path} lists no {kind} model, "
                                    f"files: {self.metadata().files}")
        return path

    def tflite(self) -> TFLiteModel:
        return TFLiteModel.from_file(self.file("tflite"))
