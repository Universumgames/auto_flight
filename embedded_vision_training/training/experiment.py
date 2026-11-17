"""One training run: dataset -> split -> train -> int8 quantize -> evaluate, all driven by one ExperimentConfig.

    exp = Experiment(ExperimentConfig(train=TrainConfig(epochs=5)))
    exp.run()                                  # everything below
    splits = exp.prepare_data()
    trained = exp.train(splits)
    exp.quantize(trained, splits)
    exp.evaluate(splits)
"""
from __future__ import annotations

from dataclasses import asdict

from tensorflow import keras

from config import ExperimentConfig
from dataset_helper import CosineDuplicates, ExactDuplicates, KaggleSource, SplitDataset, similarity
from model_artifact import ModelArtifact, TFLiteModel
from training.architecture import ModelArchitecture
from training.augmentation import default_augmentation
from training.evaluation import EvaluationReport, Evaluator, ResultsLog
from training.predictors import KerasPredictor, Predictor, TFLitePredictor
from training.quantizer import Int8Quantizer
from training.trained_model import TrainedModel
from training.trainer import Trainer


class Experiment:
    """
    architecture: defaults to the one named in config.model.architecture
    augmentation: applied to training batches, defaults to default_augmentation()
    """

    def __init__(self, config: ExperimentConfig, architecture: ModelArchitecture | None = None,
                 augmentation: keras.Sequential | None = None):
        self.config = config
        self.source = KaggleSource(config.data.slug, datasets_dir=config.paths.datasets_dir)
        self.artifact = ModelArtifact(config.model_name, config.paths.models_dir)
        self.trainer = Trainer(config, architecture, augmentation if augmentation is not None else default_augmentation())
        self.quantizer = Int8Quantizer(config.quant)
        self.results = ResultsLog(config.paths.evaluations_dir)

    # ---------------------------------------------------------------- data

    def download(self):
        return self.source.download()

    def prepare_data(self) -> SplitDataset:
        """
        Download, deduplicate and split the dataset, then drop held-out images that duplicate training images.
        Deterministic, and cheap after the first run since hashes and embeddings are cached in features.npz.
        The resulting split is written to <dataset>/split.json and summarized in metadata.json.
        """
        data = self.config.data
        duplicates = (ExactDuplicates(), CosineDuplicates(data.cosine_threshold))
        splits = (self.source.fetch()
                  .dedupe(*duplicates)
                  .split(data.split_ratios, data.split_seed)
                  .remove_leakage(*duplicates))
        manifest = splits.save()
        self.source.metadata.update({"split": {"manifest": str(manifest), "settings": asdict(splits.settings),
                                               "counts": splits.class_counts()}})
        print(f"Split written to {manifest}")
        return splits

    def analyze_similarity(self, split_names: list[str], export_duplicates: bool = False) -> similarity.SimilarityReport:
        """
        split_names: datasets to compare, any of raw, train, val, test
        export_duplicates: copy groups of identical files to <dataset>/duplicates
        """
        datasets = {"raw": self.source.fetch()}
        if set(split_names) - {"raw"}:
            datasets.update(self.prepare_data().items())
        report = similarity.compare({name: datasets[name] for name in split_names}, self.config.data.cosine_threshold,
                                    self.config.data.hash_threshold)
        report.print_report()
        report_path = report.save(self.config.paths.evaluations_dir, self.source.id)
        print(f"Report written to {report_path}")
        dup_dir = None
        if export_duplicates:
            dup_dir = report.export_file_duplicates(self.source.root / "duplicates")
            print(f"{len(report.file_duplicate_groups)} groups of identical files copied to {dup_dir}")
        self.source.metadata.update({"similarity": report.summary(report_path, dup_dir)})
        return report

    # ---------------------------------------------------------------- model

    def train(self, splits: SplitDataset) -> TrainedModel:
        return self.trainer.fit(splits, self.artifact)

    def quantize(self, trained: TrainedModel, splits: SplitDataset) -> TFLiteModel:
        """
        Quantize to int8, calibrated on the training images, and list the .tflite file in the metadata
        """
        tflite = self.quantizer.export(trained.keras_model, splits.train, trained.metadata.image_size, self.artifact)
        trained.add_file("tflite", self.artifact.tflite_path)
        return tflite

    def evaluate(self, splits: SplitDataset, trained: TrainedModel | None = None) -> list[EvaluationReport]:
        """
        Evaluate the keras and tflite model listed in the metadata, whichever exist, on the test split
        and log the results; the tflite model is compared against the keras model
        trained: the in-memory model from train(), loaded from disk otherwise
        """
        metadata = trained.metadata if trained is not None else self.artifact.metadata()
        evaluator = Evaluator(splits.test, metadata.image_size, metadata.labels, self.config.positive_class,
                              self.config.tag)

        predictors: list[Predictor] = []
        if trained is not None:
            predictors.append(KerasPredictor(trained.keras_model, self.artifact.file("keras"), self.artifact.name))
        elif "keras" in metadata.files:
            predictors.append(KerasPredictor.from_artifact(self.artifact))
        if "tflite" in metadata.files:
            predictors.append(TFLitePredictor.from_artifact(self.artifact))
        if not predictors:
            raise SystemExit(f"No model {self.artifact.name} in {self.artifact.directory}, train it first")

        reports, reference = [], None
        for predictor in predictors:
            report = evaluator.evaluate(predictor, reference)
            if predictor.kind == "keras":
                reference = report
            self.results.append(report)
            reports.append(report)
        return reports

    def run(self) -> list[EvaluationReport]:
        splits = self.prepare_data()
        trained = self.train(splits)
        self.quantize(trained, splits)
        return self.evaluate(splits, trained)
