"""ModelMetadata as C++20 constants for the vision_controller, appended to model_data.h.

Every value of the metadata json becomes a typed field of model::kMetadata. A key without a C++ field
is left out with a warning, so add new metadata here as well. The complete json is also available
as string, model::kMetadataJson.
Everything is inline constexpr, so it can be used at compile time, e.g. to size the input buffer;
the linker drops what isn't used.
Metadata of models trained before the config was stored has no config / split / history:
they are std::nullopt / empty there.
"""
from __future__ import annotations

import json
import math
import warnings
from dataclasses import asdict, fields
from typing import Any

from model_artifact.metadata import ModelMetadata

# keys of ExperimentConfig.to_dict() mapped to typed fields below, see tests/test_model_artifact.py
CONFIG_KEYS = {
    "data": ("slug", "split_ratios", "split_seed", "cosine_threshold", "hash_threshold"),
    "model": ("image_size", "channels", "architecture"),
    "train": ("epochs", "batch_size", "learning_rate", "early_stopping_patience", "reduce_lr_patience",
              "reduce_lr_factor"),
    "quant": ("calibration_samples", "seed"),
    "paths": ("root",),
    "": ("data", "model", "train", "quant", "paths", "name", "positive_class", "tag"),
}
FILE_KINDS = ("keras", "tflite", "history")
SPLIT_KEYS = ("settings", "counts")
SPLIT_SETTINGS_KEYS = ("ratios", "seed", "stratify", "source", "source_history", "history")
# keys of the dataset operations recorded by SimpleDataset / SplitDataset (op, DuplicateFilter.describe(), ...)
OPERATION_KEYS = ("op", "filter", "threshold", "hash_size", "per_class", "split", "description", "mapping",
                  "other", "removed")

HEADER = """
// ---------------------------------------------------------------- metadata (models/<name>.json)
#include <array>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

namespace model {

struct InputSpec {
    int width;
    int height;
    int channels;
    // value range of the pixels before quantization, the model rescales them itself
    float min;
    float max;
};

// model files next to models/<name>.json when the model was exported, empty if not created
struct ModelFiles {
    std::string_view keras;
    std::string_view tflite;
    std::string_view history;
};

struct DataConfig {
    std::string_view slug;  // kaggle dataset
    std::array<float, 3> split_ratios;  // train, val, test
    int split_seed;
    float cosine_threshold;  // embedding similarity above which images count as near-duplicates
    float hash_threshold;  // max share of differing dHash bits for near-duplicates
};

struct ModelConfig {
    int image_size;
    int channels;
    std::string_view architecture;
};

struct TrainConfig {
    int epochs;
    int batch_size;
    float learning_rate;
    int early_stopping_patience;
    int reduce_lr_patience;
    float reduce_lr_factor;
};

struct QuantConfig {
    int calibration_samples;
    std::optional<int> seed;
};

struct PathsConfig {
    std::string_view root;  // embedded_vision_training directory of the training run
};

struct ExperimentConfig {
    DataConfig data;
    ModelConfig model;
    TrainConfig train;
    QuantConfig quant;
    PathsConfig paths;
    std::string_view name;
    std::string_view positive_class;  // class treated as detection in the evaluation
    std::optional<std::string_view> tag;
};

struct LabelMapping {
    std::string_view from;
    std::string_view to;
};

// one step applied to the dataset, fields that don't apply to the step are empty / std::nullopt
struct DatasetOperation {
    std::string_view op;  // "dedupe", "remove_leakage", "filter", "relabel" or "merge"
    std::string_view filter;  // duplicate filter: "exact", "hash" or "cosine"
    std::optional<float> threshold;  // of the duplicate filter
    std::optional<int> hash_size;  // of the "hash" duplicate filter
    std::optional<bool> per_class;  // dedupe: only images of the same class counted as duplicates
    std::string_view split;  // remove_leakage: split the images were removed from
    std::string_view description;  // filter
    std::span<const LabelMapping> mapping;  // relabel
    std::string_view other;  // merge: name of the merged dataset
    std::optional<int> removed;  // number of images removed
};

struct ClassCount {
    std::string_view split;  // "train", "val" or "test"
    std::string_view label;
    int count;
};

struct SplitInfo {
    std::array<float, 3> ratios;  // train, val, test
    int seed;
    bool stratify;
    std::string_view source;  // name of the dataset that was split
    std::span<const DatasetOperation> source_history;  // applied before splitting, e.g. dedupe
    std::span<const DatasetOperation> history;  // applied to the splits, e.g. remove_leakage
    std::span<const ClassCount> counts;  // images per split and class
};

// per-epoch training metrics
struct History {
    std::span<const std::string_view> metrics;  // e.g. "loss", "val_accuracy"
    int epochs;
    std::span<const float> values;  // epochs x metrics, row major

    constexpr float at(int epoch, int metric) const { return values[epoch * metrics.size() + metric]; }
};

struct Metadata {
    std::string_view name;
    std::span<const std::string_view> labels;  // class names in output order
    InputSpec input;
    ModelFiles files;
    std::string_view architecture;  // empty if unknown
    std::string_view created;  // ISO timestamp of the training run, empty if unknown
    std::optional<ExperimentConfig> config;
    std::optional<SplitInfo> split;
    History history;
};

}  // namespace model
"""


def _str(value: str | None) -> str:
    # json string escapes are valid C++ escapes
    return json.dumps(value or "", ensure_ascii=False)


def _opt_str(value: str | None) -> str:
    return "std::nullopt" if value is None else _str(value)


def _float(value: float) -> str:
    value = float(value)
    if math.isnan(value):
        return "std::numeric_limits<float>::quiet_NaN()"
    if math.isinf(value):
        return f"{'-' if value < 0 else ''}std::numeric_limits<float>::infinity()"
    return f"{value!r}f"


def _opt_float(value: float | None) -> str:
    return "std::nullopt" if value is None else _float(value)


def _int(value: int) -> str:
    return str(int(value))


def _opt_int(value: int | None) -> str:
    return "std::nullopt" if value is None else _int(value)


def _bool(value: bool) -> str:
    return "true" if value else "false"


def _opt_bool(value: bool | None) -> str:
    return "std::nullopt" if value is None else _bool(value)


def _floats(values: list[float]) -> str:
    return "{" + ", ".join(_float(v) for v in values) + "}"


def _raw_string(text: str) -> str:
    delimiter = "json"
    while f"){delimiter}\"" in text:
        delimiter += "_"
    return f'R"{delimiter}({text}){delimiter}"'


def _check_keys(data: dict[str, Any], known: tuple[str, ...], where: str) -> None:
    """
    Warn about keys that have no C++ field, they are left out of the export
    """
    unknown = sorted(set(data) - set(known))
    if unknown:
        warnings.warn(f"metadata {where} has {unknown} without a C++ field, they are not exported; "
                      f"add them in {__file__}", stacklevel=2)


class CppMetadata:
    """
    Generates the C++ structs and model::kMetadata; arrays referenced by spans go to namespace model::detail
    """

    def __init__(self, metadata: ModelMetadata):
        self.metadata = metadata
        self._arrays: list[str] = []

    def _array(self, name: str, element_type: str, elements: list[str]) -> str:
        """
        Add an array to namespace detail; returns the expression to initialize a span with (empty span if no elements)
        """
        if not elements:
            return "{}"
        name = f"k{name}{len(self._arrays)}"
        self._arrays.append(f"inline constexpr {element_type} {name}[] = {{\n"
                            + "".join(f"    {e},\n" for e in elements) + "};")
        return f"detail::{name}"

    def _files(self, files: dict[str, str]) -> str:
        _check_keys(files, FILE_KINDS, "files")
        return "{" + ", ".join(f".{kind} = {_str(files.get(kind))}" for kind in FILE_KINDS) + "}"

    def _config(self, c: dict[str, Any]) -> str:
        if not c:
            return "std::nullopt"
        for section, keys in CONFIG_KEYS.items():
            _check_keys(c[section] if section else c, keys, f"config.{section}" if section else "config")
        d, m, t, q, p = c["data"], c["model"], c["train"], c["quant"], c["paths"]
        return (
            "ExperimentConfig{\n"
            "        .data = {\n"
            f"            .slug = {_str(d['slug'])},\n"
            f"            .split_ratios = {_floats(d['split_ratios'])},\n"
            f"            .split_seed = {_int(d['split_seed'])},\n"
            f"            .cosine_threshold = {_float(d['cosine_threshold'])},\n"
            f"            .hash_threshold = {_float(d['hash_threshold'])},\n"
            "        },\n"
            "        .model = {\n"
            f"            .image_size = {_int(m['image_size'])},\n"
            f"            .channels = {_int(m['channels'])},\n"
            f"            .architecture = {_str(m['architecture'])},\n"
            "        },\n"
            "        .train = {\n"
            f"            .epochs = {_int(t['epochs'])},\n"
            f"            .batch_size = {_int(t['batch_size'])},\n"
            f"            .learning_rate = {_float(t['learning_rate'])},\n"
            f"            .early_stopping_patience = {_int(t['early_stopping_patience'])},\n"
            f"            .reduce_lr_patience = {_int(t['reduce_lr_patience'])},\n"
            f"            .reduce_lr_factor = {_float(t['reduce_lr_factor'])},\n"
            "        },\n"
            "        .quant = {\n"
            f"            .calibration_samples = {_int(q['calibration_samples'])},\n"
            f"            .seed = {_opt_int(q['seed'])},\n"
            "        },\n"
            "        .paths = {\n"
            f"            .root = {_str(p['root'])},\n"
            "        },\n"
            f"        .name = {_str(c['name'])},\n"
            f"        .positive_class = {_str(c['positive_class'])},\n"
            f"        .tag = {_opt_str(c['tag'])},\n"
            "    }"
        )

    def _operation(self, op: dict[str, Any]) -> str:
        _check_keys(op, OPERATION_KEYS, f"dataset operation {op.get('op')!r}")
        mapping = self._array("Mapping", "LabelMapping",
                              [f"{{{_str(a)}, {_str(b)}}}" for a, b in op.get("mapping", {}).items()])
        return (
            "{"
            f".op = {_str(op['op'])}, "
            f".filter = {_str(op.get('filter'))}, "
            f".threshold = {_opt_float(op.get('threshold'))}, "
            f".hash_size = {_opt_int(op.get('hash_size'))}, "
            f".per_class = {_opt_bool(op.get('per_class'))}, "
            f".split = {_str(op.get('split'))}, "
            f".description = {_str(op.get('description'))}, "
            f".mapping = {mapping}, "
            f".other = {_str(op.get('other'))}, "
            f".removed = {_opt_int(op.get('removed'))}"
            "}"
        )

    def _operations(self, name: str, ops: list[dict[str, Any]]) -> str:
        return self._array(name, "DatasetOperation", [self._operation(op) for op in ops])

    def _split(self, split: dict[str, Any]) -> str:
        if not split:
            return "std::nullopt"
        _check_keys(split, SPLIT_KEYS, "split")
        s = split["settings"]
        _check_keys(s, SPLIT_SETTINGS_KEYS, "split.settings")
        counts = self._array("SplitCounts", "ClassCount",
                             [f"{{{_str(name)}, {_str(label)}, {_int(n)}}}"
                              for name, per_class in split.get("counts", {}).items() for label, n in per_class.items()])
        return (
            "SplitInfo{\n"
            f"        .ratios = {_floats(s['ratios'])},\n"
            f"        .seed = {_int(s['seed'])},\n"
            f"        .stratify = {_bool(s['stratify'])},\n"
            f"        .source = {_str(s['source'])},\n"
            f"        .source_history = {self._operations('SourceHistory', s.get('source_history', []))},\n"
            f"        .history = {self._operations('SplitHistory', s.get('history', []))},\n"
            f"        .counts = {counts},\n"
            "    }"
        )

    def _history(self, history: dict[str, list[float]]) -> str:
        metrics = list(history)
        epochs = min((len(v) for v in history.values()), default=0)
        if not epochs:
            return "{.metrics = {}, .epochs = 0, .values = {}}"
        names = self._array("HistoryMetrics", "std::string_view", [_str(m) for m in metrics])
        values = self._array("HistoryValues", "float",
                             [", ".join(_float(history[m][e]) for m in metrics) for e in range(epochs)])
        return f"{{.metrics = {names}, .epochs = {_int(epochs)}, .values = {values}}}"

    def header(self) -> str:
        meta = self.metadata
        self._arrays = []
        known = ("name", "labels", "image_size", "channels", "input_range", "files", "architecture", "created",
                 "config", "split", "history")
        _check_keys({f.name: None for f in fields(meta)}, known, "")

        body = (
            "inline constexpr Metadata kMetadata{\n"
            f"    .name = {_str(meta.name)},\n"
            f"    .labels = {self._array('Labels', 'std::string_view', [_str(l) for l in meta.labels])},\n"
            "    .input = {\n"
            f"        .width = {_int(meta.image_size)},\n"
            f"        .height = {_int(meta.image_size)},\n"
            f"        .channels = {_int(meta.channels)},\n"
            f"        .min = {_float(meta.input_range[0])},\n"
            f"        .max = {_float(meta.input_range[1])},\n"
            "    },\n"
            f"    .files = {self._files(meta.files)},\n"
            f"    .architecture = {_str(meta.architecture)},\n"
            f"    .created = {_str(meta.created)},\n"
            f"    .config = {self._config(meta.config)},\n"
            f"    .split = {self._split(meta.split)},\n"
            f"    .history = {self._history(meta.history)},\n"
            "};\n"
        )
        return (
            HEADER
            + "\nnamespace model {\n\n"
            "namespace detail {\n"
            + "\n".join(self._arrays)
            + "\n}  // namespace detail\n\n"
            "// generated from models/<name>.json\n"
            + body
            + "\n// the complete models/<name>.json, including keys without a field in kMetadata\n"
            "inline constexpr std::string_view kMetadataJson = "
            + _raw_string(json.dumps(asdict(meta), ensure_ascii=False, separators=(",", ":")))
            + ";\n"
            "\n}  // namespace model\n"
        )
