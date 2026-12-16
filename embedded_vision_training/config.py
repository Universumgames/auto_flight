"""Every setting of a training run, with its default. Nothing else in the project defines defaults.

    config = ExperimentConfig(train=TrainConfig(epochs=5))
    Experiment(config).run()

Stdlib only, it's stored in the model's metadata json and imported by dataset_helper.
"""

from __future__ import annotations

from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any

ROOT_DIR = Path(__file__).parent


@dataclass(frozen=True)
class Paths:
    """
    root: directory everything else is relative to, the embedded_vision_training directory by default
    """
    root: Path = ROOT_DIR

    @property
    def models_dir(self) -> Path:
        return self.root / "models"

    @property
    def evaluations_dir(self) -> Path:
        return self.models_dir / "evaluations"

    @property
    def datasets_dir(self) -> Path:
        return self.root / "datasets"


@dataclass(frozen=True)
class DataConfig:
    """
    slug: kaggle dataset 'owner/dataset-name'
    split_ratios: share of train, val and test images
    split_seed: seed of the split shuffle
    cosine_threshold: embedding similarity above which two images count as near-duplicates
    hash_threshold: max share of differing dHash bits for two images to count as near-duplicates
    """
    slug: str = "warcoder/flamevision-dataset-for-wildfire-classification"
    split_ratios: tuple[float, float, float] = (0.6, 0.2, 0.2)
    split_seed: int = 42
    cosine_threshold: float = 0.99
    hash_threshold: float = 0.08


@dataclass(frozen=True)
class ModelConfig:
    """
    image_size: width == height of the model input
    channels: color channels of the model input (3 for RGB)
    architecture: key of training.architecture.ARCHITECTURES
    """
    image_size: int = 96
    channels: int = 3
    architecture: str = "dscnn"


@dataclass(frozen=True)
class TrainConfig:
    epochs: int = 20
    batch_size: int = 32
    learning_rate: float = 1e-3
    early_stopping_patience: int = 8
    reduce_lr_patience: int = 4
    reduce_lr_factor: float = 0.5


@dataclass(frozen=True)
class QuantConfig:
    """
    calibration_samples: training images used to calibrate the int8 ranges
    seed: seed for picking the calibration images, None picks different ones every run
    """
    calibration_samples: int = 200
    seed: int | None = None


@dataclass(frozen=True)
class ExperimentConfig:
    """
    name: model name, defaults to the dataset slug with '/' -> '_' (what the vision_controller build expects)
    positive_class: class treated as 'detection' for recall / false alarms / AUC
    tag: free-text note stored with the evaluation results
    """
    data: DataConfig = field(default_factory=DataConfig)
    model: ModelConfig = field(default_factory=ModelConfig)
    train: TrainConfig = field(default_factory=TrainConfig)
    quant: QuantConfig = field(default_factory=QuantConfig)
    paths: Paths = field(default_factory=Paths)
    name: str | None = None
    positive_class: str = "fire"
    tag: str | None = None

    @property
    def model_name(self) -> str:
        return self.name or self.data.slug.replace("/", "_")

    def to_dict(self) -> dict[str, Any]:
        d = asdict(self)
        d["paths"] = {"root": str(self.paths.root)}
        d["name"] = self.model_name
        return d
