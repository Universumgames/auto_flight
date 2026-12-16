"""Evaluate .keras and/or int8 .tflite models on a held-out test set.

Produces comparable numbers per model:
  * accuracy, balanced accuracy, macro F1 (with bootstrap 95% CIs)
  * per-class precision / recall / F1
  * for the positive class (default "fire"): recall (= detection rate),
    miss rate, false alarm rate, ROC-AUC and PR-AUC from the class score
  * confusion matrix
  * model size (file bytes) and, for .keras models, parameter count
  * when compared against a reference (the .keras model of a .tflite one, the host .tflite model of an on-device
    run): prediction agreement and accuracy drop, for .tflite vs .keras the drop caused by int8 quantization
  * for on-device runs (training/device.py): latency per image on the board

ResultsLog writes a full JSON report per model to <out-dir>/<model>.<kind>.json and
appends one flat row to <out-dir>/results.csv, so runs can be compared later.
"""
from __future__ import annotations

import csv
import json
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path

import numpy as np
from sklearn.metrics import (
    accuracy_score,
    average_precision_score,
    balanced_accuracy_score,
    confusion_matrix,
    f1_score,
    precision_recall_fscore_support,
    roc_auc_score,
)

from dataset_helper import SimpleDataset
from training.predictors import Predictor

BOOTSTRAP_SAMPLES = 1000
BOOTSTRAP_SEED = 0

CSV_COLUMNS = [
    "timestamp", "model", "kind", "tag", "test_dir", "n_images",
    "accuracy", "accuracy_ci_low", "accuracy_ci_high",
    "balanced_accuracy", "macro_f1", "macro_f1_ci_low", "macro_f1_ci_high",
    "positive_class", "pos_precision", "pos_recall", "pos_recall_ci_low", "pos_recall_ci_high",
    "false_alarm_rate", "roc_auc", "pr_auc",
    "size_kb", "params", "agreement_with_keras", "quantization_accuracy_drop",
    "reference_kind", "agreement_with_reference", "accuracy_drop", "latency_ms_mean", "latency_ms_p95",
]


# ---------------------------------------------------------------- metrics

def _bootstrap_ci(labels: np.ndarray, predictions: np.ndarray, metric, rng: np.random.Generator) -> tuple[float, float]:
    n = len(labels)
    values = []
    for _ in range(BOOTSTRAP_SAMPLES):
        idx = rng.integers(0, n, n)
        values.append(metric(labels[idx], predictions[idx]))
    low, high = np.nanpercentile(values, [2.5, 97.5])
    return float(low), float(high)


def compute_metrics(labels: np.ndarray, scores: np.ndarray, class_names: list[str], positive_class: str | None) -> dict:
    predictions = scores.argmax(axis=1)
    class_ids = list(range(len(class_names)))
    rng = np.random.default_rng(BOOTSTRAP_SEED)

    macro_f1 = lambda y, p: f1_score(y, p, labels=class_ids, average="macro", zero_division=0)
    precision, recall, f1, support = precision_recall_fscore_support(
        labels, predictions, labels=class_ids, zero_division=0
    )

    metrics = {
        "n_images": int(len(labels)),
        "accuracy": float(accuracy_score(labels, predictions)),
        "accuracy_ci95": _bootstrap_ci(labels, predictions, accuracy_score, rng),
        "balanced_accuracy": float(balanced_accuracy_score(labels, predictions)),
        "macro_f1": float(macro_f1(labels, predictions)),
        "macro_f1_ci95": _bootstrap_ci(labels, predictions, macro_f1, rng),
        "per_class": {
            name: {"precision": float(precision[i]), "recall": float(recall[i]), "f1": float(f1[i]),
                   "support": int(support[i])}
            for i, name in enumerate(class_names)
        },
        "confusion_matrix": confusion_matrix(labels, predictions, labels=class_ids).tolist(),
    }

    if positive_class in class_names:
        pos = class_names.index(positive_class)
        is_pos = labels == pos
        pred_pos = predictions == pos
        pos_recall = lambda y, p: np.mean(p[y == pos] == pos) if np.any(y == pos) else np.nan
        metrics["positive_class"] = {
            "name": positive_class,
            "precision": float(precision[pos]),
            "recall": float(recall[pos]),
            "recall_ci95": _bootstrap_ci(labels, predictions, pos_recall, rng),
            "miss_rate": float(1 - recall[pos]),
            # share of negative images that raise a (false) alarm
            "false_alarm_rate": float(np.mean(pred_pos[~is_pos])) if np.any(~is_pos) else float("nan"),
            # threshold-independent: how well the positive-class score ranks positives above negatives
            "roc_auc": float(roc_auc_score(is_pos, scores[:, pos])) if 0 < is_pos.sum() < len(labels) else float("nan"),
            "pr_auc": float(average_precision_score(is_pos, scores[:, pos])) if is_pos.any() else float("nan"),
        }
    return metrics


# ---------------------------------------------------------------- report

@dataclass
class EvaluationReport:
    """
    Metrics of one model on one test set
    predictions: predicted class index per test image, used to compare models, not saved
    """
    model: str
    kind: str
    path: Path
    test_dir: Path
    image_size: int
    class_names: list[str]
    metrics: dict
    predictions: np.ndarray = field(repr=False)
    tag: str | None = None
    timestamp: str = field(default_factory=lambda: datetime.now().isoformat(timespec="seconds"))

    def compare_to(self, reference: EvaluationReport) -> None:
        """
        Add agreement with and accuracy drop from reference, e.g. the keras model this tflite model was quantized from
        or the host tflite model of an on-device run
        """
        agreement = float(np.mean(self.predictions == reference.predictions))
        drop = float(self.metrics["accuracy"] - reference.metrics["accuracy"])
        self.metrics.update(reference_kind=reference.kind, agreement_with_reference=agreement, accuracy_drop=drop)
        if reference.kind == "keras":
            self.metrics["agreement_with_keras"] = agreement
            self.metrics["quantization_accuracy_drop"] = drop

    def to_dict(self) -> dict:
        return {
            "timestamp": self.timestamp, "model": self.model, "kind": self.kind, "path": str(self.path),
            "tag": self.tag, "test_dir": str(self.test_dir), "image_size": self.image_size,
            "class_names": self.class_names, "metrics": self.metrics,
        }

    def to_csv_row(self) -> dict:
        m = self.metrics
        p = m.get("positive_class", {})
        return {
            "timestamp": self.timestamp, "model": self.model, "kind": self.kind,
            "tag": self.tag or "", "test_dir": str(self.test_dir), "n_images": m["n_images"],
            "accuracy": m["accuracy"], "accuracy_ci_low": m["accuracy_ci95"][0], "accuracy_ci_high": m["accuracy_ci95"][1],
            "balanced_accuracy": m["balanced_accuracy"], "macro_f1": m["macro_f1"],
            "macro_f1_ci_low": m["macro_f1_ci95"][0], "macro_f1_ci_high": m["macro_f1_ci95"][1],
            "positive_class": p.get("name", ""), "pos_precision": p.get("precision", ""), "pos_recall": p.get("recall", ""),
            "pos_recall_ci_low": p.get("recall_ci95", ("", ""))[0], "pos_recall_ci_high": p.get("recall_ci95", ("", ""))[1],
            "false_alarm_rate": p.get("false_alarm_rate", ""), "roc_auc": p.get("roc_auc", ""), "pr_auc": p.get("pr_auc", ""),
            "size_kb": m.get("size_kb", ""), "params": m.get("params", ""),
            "agreement_with_keras": m.get("agreement_with_keras", ""),
            "quantization_accuracy_drop": m.get("quantization_accuracy_drop", ""),
            "reference_kind": m.get("reference_kind", ""),
            "agreement_with_reference": m.get("agreement_with_reference", ""),
            "accuracy_drop": m.get("accuracy_drop", ""),
            "latency_ms_mean": m.get("latency_ms", {}).get("mean", ""),
            "latency_ms_p95": m.get("latency_ms", {}).get("p95", ""),
        }

    def print(self) -> None:
        m, class_names = self.metrics, self.class_names
        lo, hi = m["accuracy_ci95"]
        print(f"\n=== {self.path.name} ({m['n_images']} images) ===")
        print(f"accuracy          {m['accuracy']:.4f}  [95% CI {lo:.4f}-{hi:.4f}]")
        print(f"balanced accuracy {m['balanced_accuracy']:.4f}")
        lo, hi = m["macro_f1_ci95"]
        print(f"macro F1          {m['macro_f1']:.4f}  [95% CI {lo:.4f}-{hi:.4f}]")
        if "positive_class" in m:
            p = m["positive_class"]
            lo, hi = p["recall_ci95"]
            print(f"'{p['name']}' recall      {p['recall']:.4f}  [95% CI {lo:.4f}-{hi:.4f}]  (miss rate {p['miss_rate']:.4f})")
            print(f"'{p['name']}' precision   {p['precision']:.4f}")
            print(f"false alarm rate  {p['false_alarm_rate']:.4f}")
            print(f"ROC-AUC / PR-AUC  {p['roc_auc']:.4f} / {p['pr_auc']:.4f}")
        print(f"\n{'class':>10} {'prec':>7} {'recall':>7} {'f1':>7} {'n':>6}")
        for cls, v in m["per_class"].items():
            print(f"{cls:>10} {v['precision']:7.4f} {v['recall']:7.4f} {v['f1']:7.4f} {v['support']:6d}")
        print("\nconfusion matrix (rows=true, cols=predicted):", class_names)
        for cls, row in zip(class_names, m["confusion_matrix"]):
            print(f"{cls:>10} {row}")
        if "size_kb" in m:
            params = f", {m['params']:,} params" if m.get("params") else ""
            print(f"\nmodel size {m['size_kb']:.1f} KB{params}")
        if "latency_ms" in m:
            t = m["latency_ms"]
            print(f"on-device latency {t['mean']:.0f} ms mean, {t['median']:.0f} median, {t['p95']:.0f} p95, "
                  f"{t['max']:.0f} max (decode + preprocessing + inference)")
        if "agreement_with_reference" in m:
            drop_name = "quantization accuracy drop" if m["reference_kind"] == "keras" else "accuracy drop"
            print(f"agreement with {m['reference_kind']} {m['agreement_with_reference']:.4f}, "
                  f"{drop_name} {m['accuracy_drop']:+.4f}")


class ResultsLog:
    """
    Evaluation results of all runs: <out_dir>/<model>.<kind>.json per model and one row per run in results.csv
    """

    def __init__(self, out_dir: Path):
        self.out_dir = out_dir

    @property
    def csv_path(self) -> Path:
        return self.out_dir / "results.csv"

    def append(self, report: EvaluationReport) -> Path:
        self.out_dir.mkdir(parents=True, exist_ok=True)
        json_path = self.out_dir / f"{report.model}.{report.kind}.json"
        json_path.write_text(json.dumps(report.to_dict(), indent=2))

        self._migrate_csv()
        new_file = not self.csv_path.exists()
        with open(self.csv_path, "a", newline="") as f:
            writer = csv.DictWriter(f, fieldnames=CSV_COLUMNS)
            if new_file:
                writer.writeheader()
            writer.writerow({k: (f"{v:.6f}" if isinstance(v, float) else v) for k, v in report.to_csv_row().items()})
        print(f"\nWrote {json_path} and appended to {self.csv_path}")
        return json_path

    def _migrate_csv(self) -> None:
        """
        Rewrite results.csv with the current columns if it was written with other ones, missing values stay empty
        """
        if not self.csv_path.exists():
            return
        with open(self.csv_path, newline="") as f:
            reader = csv.DictReader(f)
            if reader.fieldnames == CSV_COLUMNS:
                return
            rows = list(reader)
        with open(self.csv_path, "w", newline="") as f:
            writer = csv.DictWriter(f, fieldnames=CSV_COLUMNS, extrasaction="ignore")
            writer.writeheader()
            writer.writerows(rows)


# ---------------------------------------------------------------- evaluator

class Evaluator:
    """
    Evaluates models on the same test set, the images are loaded once
    class_names: class order of the model outputs, must match the test set's
    positive_class: class treated as 'detection' for recall / false alarms / AUC
    """

    def __init__(self, test: SimpleDataset, image_size: int, class_names: list[str] | None = None,
                 positive_class: str | None = "fire", tag: str | None = None):
        if class_names is not None and list(class_names) != list(test.class_names):
            raise SystemExit(f"Model classes {list(class_names)} don't match the test classes {list(test.class_names)}")
        self.test = test
        self.image_size = image_size
        self.class_names = list(test.class_names)
        self.positive_class = positive_class
        self.tag = tag
        self.test_dir = test.root / test.name
        self.images, self.labels = test.to_numpy(image_size)
        print(f"Evaluating on {len(self.images)} test images from {self.test_dir}, classes: {self.class_names}")

    def evaluate(self, predictor: Predictor, reference: EvaluationReport | None = None) -> EvaluationReport:
        """
        reference: report of the model predictor was derived from, e.g. the keras model of a tflite model
        """
        return self.report(predictor, predictor.predict(self.images), reference)

    def report(self, predictor: Predictor, scores: np.ndarray, reference: EvaluationReport | None = None,
               latencies_ms: np.ndarray | None = None) -> EvaluationReport:
        """
        Report of class scores the predictor computed elsewhere, e.g. on the device, in the order of the test images
        latencies_ms: time per image, summarized in the metrics
        """
        m = compute_metrics(self.labels, scores, self.class_names, self.positive_class)
        if latencies_ms is not None:
            m["latency_ms"] = {"mean": float(np.mean(latencies_ms)), "median": float(np.median(latencies_ms)),
                               "p95": float(np.percentile(latencies_ms, 95)), "max": float(np.max(latencies_ms))}
        m["size_kb"] = predictor.path.stat().st_size / 1024
        if predictor.params is not None:
            m["params"] = predictor.params

        report = EvaluationReport(
            model=predictor.name, kind=predictor.kind, path=predictor.path, test_dir=self.test_dir,
            image_size=self.image_size, class_names=self.class_names, metrics=m,
            predictions=scores.argmax(axis=1), tag=self.tag,
        )
        if reference is not None:
            report.compare_to(reference)
        report.print()
        return report
