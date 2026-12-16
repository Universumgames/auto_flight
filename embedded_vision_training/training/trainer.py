from dataclasses import asdict
from datetime import datetime

from tensorflow import keras

from config import ExperimentConfig
from dataset_helper import SplitDataset
from model_artifact import ModelArtifact, ModelMetadata
from training.architecture import ModelArchitecture, architecture_by_name
from training.trained_model import TrainedModel


class Trainer:
    """
    Trains a new model of the given architecture on the train split, validated on the val split
    architecture: defaults to the one named in config.model.architecture
    augmentation: applied to every training batch
    """

    def __init__(self, config: ExperimentConfig, architecture: ModelArchitecture | None = None,
                 augmentation: keras.Sequential | None = None):
        self.config = config
        self.architecture = architecture or architecture_by_name(config.model.architecture)
        self.augmentation = augmentation

    def _callbacks(self, artifact: ModelArtifact) -> list[keras.callbacks.Callback]:
        train = self.config.train
        return [
            keras.callbacks.ModelCheckpoint(
                artifact.keras_path, monitor="val_accuracy", save_best_only=True, verbose=1
            ),
            keras.callbacks.EarlyStopping(monitor="val_accuracy", patience=train.early_stopping_patience,
                                          restore_best_weights=True),
            keras.callbacks.ReduceLROnPlateau(monitor="val_loss", factor=train.reduce_lr_factor,
                                              patience=train.reduce_lr_patience),
        ]

    def fit(self, splits: SplitDataset, artifact: ModelArtifact) -> TrainedModel:
        """
        Train, then save model, labels, metadata and history into artifact
        """
        model_cfg, train = self.config.model, self.config.train
        model = self.architecture.build(artifact.name, len(splits.class_names),
                                        (model_cfg.image_size, model_cfg.image_size, model_cfg.channels))
        model.compile(
            optimizer=keras.optimizers.Adam(train.learning_rate),
            loss="sparse_categorical_crossentropy",
            metrics=["accuracy"],
        )
        model.summary()

        train_ds = splits.train.to_tf(model_cfg.image_size, train.batch_size, self.augmentation, shuffle=True)
        val_ds = splits.val.to_tf(model_cfg.image_size, train.batch_size)  # never augment validation data

        artifact.directory.mkdir(parents=True, exist_ok=True)
        created = datetime.now().isoformat(timespec="seconds")
        history = model.fit(train_ds, validation_data=val_ds, epochs=train.epochs, callbacks=self._callbacks(artifact))

        metadata = ModelMetadata(
            name=artifact.name,
            labels=list(splits.class_names),
            image_size=model_cfg.image_size,
            channels=model_cfg.channels,
            architecture=self.architecture.name,
            created=created,
            config=self.config.to_dict(),
            split={"settings": asdict(splits.settings), "counts": splits.class_counts()},
            history={k: [float(v) for v in values] for k, values in history.history.items()},
        )
        trained = TrainedModel(model, artifact, metadata)
        # ModelCheckpoint already wrote the best model, but make sure it exists
        # even if val_accuracy never improved from -inf.
        trained.save(overwrite_model=False)
        return trained
