from __future__ import annotations

import csv
from dataclasses import dataclass
from pathlib import Path

from tensorflow import keras

from model_artifact import ModelArtifact, ModelMetadata


@dataclass
class TrainedModel:
    """
    A trained float model together with where it's stored and how it was trained
    """
    keras_model: keras.Model
    artifact: ModelArtifact
    metadata: ModelMetadata

    @classmethod
    def load(cls, artifact: ModelArtifact) -> TrainedModel:
        return cls(keras.models.load_model(artifact.file("keras")), artifact, artifact.metadata())

    def save(self, overwrite_model: bool = True) -> None:
        """
        Write the keras model, history and the metadata listing them
        overwrite_model: if False, an existing .keras file is kept, e.g. the best checkpoint written during training
        """
        self.artifact.directory.mkdir(parents=True, exist_ok=True)
        if overwrite_model or not self.artifact.keras_path.exists():
            self.keras_model.save(self.artifact.keras_path)
        self.add_file("keras", self.artifact.keras_path, save=False)
        if self._save_history():
            self.add_file("history", self.artifact.history_path, save=False)
        self.metadata.save(self.artifact.metadata_path)
        print(f"\nSaved model to {self.artifact.keras_path}, metadata to {self.artifact.metadata_path}")

    def add_file(self, kind: str, path: Path, save: bool = True) -> None:
        """
        List a file derived from this model in the metadata, e.g. the quantized .tflite model
        """
        self.metadata = self.metadata.with_file(kind, path, self.artifact.directory)
        if save:
            self.metadata.save(self.artifact.metadata_path)

    def _save_history(self) -> bool:
        history = self.metadata.history
        if not history:
            return False
        columns = list(history)
        with open(self.artifact.history_path, "w", newline="") as f:
            writer = csv.writer(f)
            writer.writerow(["epoch", *columns])
            for epoch, values in enumerate(zip(*(history[c] for c in columns))):
                writer.writerow([epoch, *values])
        return True
