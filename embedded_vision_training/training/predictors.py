from __future__ import annotations

from pathlib import Path
from typing import Protocol

import numpy as np
from ai_edge_litert.interpreter import Interpreter

from model_artifact import ModelArtifact


class Predictor(Protocol):
    """
    A model that maps images (n, size, size, channels) float32 in 0..255 to class scores (n, classes)
    name: model name, kind: "keras" or "tflite", path: model file
    params: parameter count, if known
    """
    name: str
    kind: str
    path: Path
    params: int | None

    def predict(self, images: np.ndarray) -> np.ndarray: ...


class KerasPredictor:
    kind = "keras"

    def __init__(self, model, path: Path, name: str | None = None):
        """
        model: keras.Model, e.g. TrainedModel.keras_model
        """
        self.model = model
        self.path = path
        self.name = name or model.name
        self.params = int(model.count_params())

    @classmethod
    def from_artifact(cls, artifact: ModelArtifact) -> KerasPredictor:
        from tensorflow import keras  # lazy: TF import is slow and not needed for tflite-only runs

        path = artifact.file("keras")
        return cls(keras.models.load_model(path), path, artifact.name)

    def predict(self, images: np.ndarray) -> np.ndarray:
        return self.model.predict(images, batch_size=64, verbose=0)


class TFLitePredictor:
    """
    Runs the int8 model image by image (like on the ESP32), returns dequantized class scores
    """
    kind = "tflite"
    params = None

    def __init__(self, path: Path, name: str | None = None):
        self.path = path
        self.name = name or ModelArtifact.from_path(path).name

    @classmethod
    def from_artifact(cls, artifact: ModelArtifact) -> TFLitePredictor:
        return cls(artifact.file("tflite"), artifact.name)

    @staticmethod
    def quantize_input(image_float: np.ndarray, scale: float, zero_point: int) -> np.ndarray:
        return np.clip(np.round(image_float / scale + zero_point), -128, 127).astype(np.int8)

    def predict(self, images: np.ndarray) -> np.ndarray:
        interpreter = Interpreter(model_path=str(self.path))
        interpreter.allocate_tensors()
        input_details = interpreter.get_input_details()[0]
        output_details = interpreter.get_output_details()[0]
        in_scale, in_zero_point = input_details["quantization"]
        out_scale, out_zero_point = output_details["quantization"]

        scores = []
        for image in images:
            interpreter.set_tensor(input_details["index"],
                                   self.quantize_input(image, in_scale, in_zero_point)[np.newaxis, ...])
            interpreter.invoke()
            raw = interpreter.get_tensor(output_details["index"])[0].astype(np.float32)
            scores.append((raw - out_zero_point) * out_scale if out_scale else raw)
        return np.stack(scores)

    def analyze(self) -> None:
        """
        Print the ops and tensors of the model
        """
        import tensorflow

        tensorflow.lite.experimental.Analyzer.analyze(model_path=str(self.path))
