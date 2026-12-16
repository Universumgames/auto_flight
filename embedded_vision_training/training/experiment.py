"""One training run: dataset -> split -> train -> int8 quantize -> evaluate, all driven by one ExperimentConfig.

    exp = Experiment(ExperimentConfig(train=TrainConfig(epochs=5)))
    exp.run()                                  # everything below
    splits = exp.prepare_data()
    trained = exp.train(splits)
    exp.quantize(trained, splits)
    exp.evaluate(splits)
    exp.evaluate_device(splits, samples=100)   # the int8 model on the vision_controller, over the serial console
"""
from __future__ import annotations

from dataclasses import asdict

import numpy as np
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

    def evaluate_device(self, splits: SplitDataset, port: str | None = None, baud: int = 115200,
                        samples: int | None = 100, seed: int | None = None, max_side: int = 640, fresh: bool = False,
                        line_delay: float = 0.002) -> EvaluationReport:
        """
        Classify a random subset of the test split on the vision_controller (its `infer_b64` CLI command) and compare
        it to the host tflite model on the same images; the firmware has to embed the same model as
        models/<name>.tflite
        samples: number of test images to classify, None for all
        seed: seed of the random subset, a new one every run if None; pass the printed one to repeat a subset, e.g.
            to continue an interrupted run
        max_side: test images are downscaled to this longer side before sending
        fresh: ignore the scores cached from an earlier, interrupted run
        line_delay: initial pause after every pasted line, raised automatically when the board loses input
        """
        from training.device import DeviceConnection, DevicePredictor  # lazy: needs pyserial and a board

        metadata = self.artifact.metadata()
        if "tflite" not in metadata.files:
            raise SystemExit(f"No tflite model {self.artifact.name} in {self.artifact.directory}, run the pipeline first")
        test = splits.test
        if samples is not None and samples < len(test):
            test = self._sample(test, samples, seed)

        evaluator = Evaluator(test, metadata.image_size, metadata.labels, self.config.positive_class, self.config.tag)
        reference = evaluator.evaluate(TFLitePredictor.from_artifact(self.artifact))

        with DeviceConnection(port, baud, line_delay=line_delay) as connection:
            predictor = DevicePredictor(connection, self.artifact.file("tflite"), self.artifact.name,
                                        evaluator.class_names,
                                        self.config.paths.evaluations_dir / f"{self.artifact.name}.device.jsonl",
                                        max_side, fresh)
            scores, latencies = predictor.predict_paths(list(test.paths))

        report = evaluator.report(predictor, scores, reference, latencies)
        self._print_disagreements(test, reference, report)
        self.results.append(report)
        return report

    @staticmethod
    def _sample(test, samples: int, seed: int | None = None):
        """
        Random subset of samples images, a new one every run unless seed is given; the seed is printed
        """
        if seed is None:
            seed = int(np.random.SeedSequence().generate_state(1)[0])
        keep = np.random.default_rng(seed).choice(len(test), samples, replace=False)
        subset = test.subset(sorted(keep.tolist()), step={"op": "sample", "samples": samples, "seed": seed})
        print(f"Random subset of {samples} of {len(test)} test images {subset.class_counts()}, seed {seed} "
              f"(--seed {seed} picks the same images again)")
        return subset

    @staticmethod
    def _print_disagreements(test, reference: EvaluationReport, report: EvaluationReport, max_lines: int = 20) -> None:
        differ = np.flatnonzero(reference.predictions != report.predictions)
        if not len(differ):
            print(f"\n{report.kind} and {reference.kind} agree on every image")
            return
        names = report.class_names
        print(f"\n{len(differ)} images where {report.kind} and {reference.kind} disagree "
              f"(true -> {reference.kind} / {report.kind}):")
        for i in differ[:max_lines]:
            path = test.paths[i]
            print(f"  {path.parent.name}/{path.name}: {test.labels[i]} -> {names[reference.predictions[i]]} / "
                  f"{names[report.predictions[i]]}")
        if len(differ) > max_lines:
            print(f"  ... and {len(differ) - max_lines} more")

    def run(self) -> list[EvaluationReport]:
        splits = self.prepare_data()
        trained = self.train(splits)
        self.quantize(trained, splits)
        return self.evaluate(splits, trained)
