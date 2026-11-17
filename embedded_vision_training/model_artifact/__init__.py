"""The files of a trained model and what they contain, without the training dependencies.

Stdlib only (and Python 3.9 compatible): the vision_controller's CMake build runs
`python3 -m model_artifact.export` with whatever Python it finds, no venv.
tests/test_model_artifact.py checks that no third-party module gets imported.
"""
from model_artifact.artifact import ModelArtifact
from model_artifact.metadata import ModelMetadata
from model_artifact.tflite import TFLiteModel

__all__ = [
    "ModelArtifact",
    "ModelMetadata",
    "TFLiteModel",
]
