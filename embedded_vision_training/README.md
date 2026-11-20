# Fire/Smoke CNN Training

Trains a small image classifier (fire / smoke / none) and exports it as an
int8-quantized TensorFlow Lite model, ready to embed into the
[`vision_controller`](../vision_controller) ESP-IDF project.

## Pipeline

Everything runs through `cli.py --mode <mode> --slug <kaggle slug>`; the
`make` targets wrap it. Files are named after the slug with `/` replaced by
`_` (`<id>` below).

```
kaggle dataset
        │  --mode download
        ▼
datasets/<id>/raw/<class>/*.jpg
        │  --mode split
        ▼
datasets/<id>/{train,val,test}/<class>/*.jpg
        │  --mode train
        ▼
models/<id>.json (metadata), .keras, .history.csv
        │  training/quantizer.py (int8 quantization, part of --mode full)
        ▼
models/<id>.tflite
        │  --mode eval (sanity check accuracy after quantization)
        │  python3 -m model_artifact.export (run by the vision_controller build)
        ▼
<vision_controller build>/components/cnn/model_data.{h,cc}
```

## Setup

Requires [uv](https://docs.astral.sh/uv/). It installs the pinned Python
version (`.python-version`) and the locked dependencies (`uv.lock`):

```bash
uv sync        # or: make venv
```

Run the CLI with `uv run cli.py ...` (the `make` targets below do this for
you), or `source .venv/bin/activate` to use the environment directly.
Add dependencies with `uv add <package>`.

## 1. Get data

```bash
make download   # pulls the dataset via kagglehub into datasets/<id>/raw/
                # (needs a Kaggle account/API token; see dataset_helper/sources.py)
```

Images end up in `datasets/<id>/raw/<class>/*.jpg`, one folder per class.
Folder names become the model's class labels (sorted alphabetically); known
aliases such as `nofire` are mapped to `none`. You need at least two
classes, and "none" (negative/background images) matters as much as the
positive classes for a usable detector. The default dataset does NOT
include smoke.

`make similarity` checks the raw images for duplicates and near-duplicates
and copies identical files to `datasets/<id>/duplicates/`.

Dataset handling lives in `dataset_helper` as chainable, immutable objects:
a `SimpleDataset` is a list of (image path, label) samples, a `SplitDataset`
holds its train/val/test subsets. Operations return new datasets pointing at
the same files in `raw/`, nothing is copied:

```python
splits = (KaggleSource(slug).fetch()
          .dedupe(ExactDuplicates(), CosineDuplicates(0.99))
          .split((0.6, 0.2, 0.2), seed=42)
          .remove_leakage(ExactDuplicates(), CosineDuplicates(0.99)))
splits.save()                                  # datasets/<id>/split.json
splits.analyze().print_report()                # similarity report
train_ds = splits.train.to_tf(96, 32, default_augmentation(), shuffle=True)
```

Hashes and embeddings are cached per image in `datasets/<id>/features.npz`,
so deduplication and similarity reports only embed new images.

## 2. Run the pipeline

```bash
make pipeline  # download + split, train, int8-quantize, evaluate on the test set
```

or step by step:

```bash
make prepare   # dedupes and splits datasets/<id>/raw 60/20/20 into datasets/<id>/split.json
make train     # trains the CNN (keras model only, no .tflite)
make evaluate  # metrics of the .keras and .tflite model (whichever exist) on the test set
```

`make evaluate` only has a `.tflite` model to compare after `make pipeline`.

### Evaluate on the device

`make evaluate_device` runs a random subset of the test set through the `infer_b64` CLI command of the
[`vision_controller`](../vision_controller) over its serial console, so the numbers include the board's
JPEG decoder, center crop / resize and the TFLite Micro int8 kernels. Flash the firmware built with the
same model first and close `idf.py monitor` (only one program can open the port).

```bash
make evaluate_device                     # 100 random test images, a new subset every run
make evaluate_device SAMPLES=300 TAG="first board run"
make evaluate_device SEED=1234567        # the same images as the run that printed seed 1234567
make evaluate_device SAMPLES=0           # the whole test set
```

The seed of the subset is printed at the start of every run (`--samples`, `--seed` on the CLI).

Images are downscaled to 640 px (`--max-side`) and re-saved as baseline JPEG before sending. The board's
USB-Serial-JTAG driver drops input once its RX buffer is full, so the transfer is flow controlled: the
evaluator runs `infer_b64 --ack`, the board answers `ACK <lines>` every 16 lines (`kAckLines` in
`vision_controller/main/main.cpp`, the RX buffer is enlarged to 4 KB for it) and the next lines are sent
after the ack. Older firmware without `--ack` gets the lines with a 2 ms pause each (`--line-delay`). If the
size the board reports doesn't match, the image is resent (with a doubled pause without acks). The report
has the usual metrics plus the on-device latency (decode + preprocessing + inference) and the agreement
with the host `.tflite` model on the same images, followed by the images where the two disagree. It is
logged as kind `device` in `models/evaluations/`. Scores are cached per image in
`models/evaluations/<id>.device.jsonl`, so an interrupted run continues where it stopped when it is
started again with the same seed, and images of earlier subsets aren't sent again (`--fresh` starts over;
the cache is also dropped when the local `.tflite` changes).

All defaults live in `config.py` (`ExperimentConfig` and its parts). They can
be overridden per call, e.g.
`make pipeline EPOCHS=5 BATCH_SIZE=64 SLUG=owner/other-dataset NAME=test TAG="bs 64"`. When using
another dataset, set `CNN_MODEL_NAME` in the vision_controller CMake cache
to the matching `<id>` so the firmware embeds that model.

## Model

`training/architecture.py` (`DepthwiseSeparableCNN`) builds a small depthwise-separable CNN (same
architectural family as MobileNet / the TFLite Micro "person detection"
reference model): 96x96x3 input, ~5 depthwise-separable blocks, global
average pooling, dense softmax head. This is deliberately small -- the ESP32
needs to fit the whole interpreter, tensor arena, and activations in a few
hundred KB of RAM, not just the model weights. If you need more accuracy and
have headroom (e.g. an S3 board with PSRAM), widen the `filters` in
`architecture.py` and/or increase `IMAGE_SIZE` (`make ... IMAGE_SIZE=128`);
both directly trade off against the tensor arena size (`kArenaSize` in
`vision_controller/components/cnn/CNN.cpp`).

## Why int8 quantization

TensorFlow Lite Micro on ESP32 needs a fully integer-quantized model (int8
weights, activations, input and output) -- there's no practical float32
inference path at any useful framerate without an FPU-heavy CPU. This
happens in `training/quantizer.py` via post-training quantization, using a
sample of the training set as the representative dataset TFLite needs to
compute per-tensor quantization ranges. `--mode eval` re-checks accuracy
after quantization since int8 rounding can occasionally hurt a borderline
class more than others.

## Code structure

```
config.py          every setting and its default (ExperimentConfig, DataConfig, TrainConfig, ...)
cli.py             argparse -> ExperimentConfig -> Experiment
dataset_helper/    SimpleDataset, SplitDataset, sources, duplicate filters, similarity report
training/          needs the venv (tensorflow, sklearn, ...)
  experiment.py    Experiment: prepare_data -> train -> quantize -> evaluate, or run() for all
  trainer.py       Trainer.fit(splits, artifact) -> TrainedModel
  architecture.py  ModelArchitecture protocol, DepthwiseSeparableCNN
  quantizer.py     Int8Quantizer
  predictors.py    KerasPredictor, TFLitePredictor
  evaluation.py    Evaluator -> EvaluationReport, ResultsLog (models/evaluations/)
  device.py        DeviceConnection (serial client of the infer_b64 command), DevicePredictor
model_artifact/    stdlib only, runs with any python3 >= 3.9 without the venv
  artifact.py      ModelArtifact: the files of one model (models/<name>.*)
  metadata.py      ModelMetadata: models/<name>.json (labels, input size, model file paths, config, history)
  export/          C export for the vision_controller: python3 -m model_artifact.export
                   writes model_data.cc (g_model, registerModelOps) and model_data.h, which also holds
                   every metadata value as constexpr C++20 structs: model::kMetadata (labels, input,
                   files, config, split with its dataset operations and counts, history); json keys
                   without a C++ field in export/cpp_metadata.py are left out with a warning;
                   the complete json is in model::kMetadataJson
```

```python
exp = Experiment(ExperimentConfig(train=TrainConfig(epochs=5), name="test"))
splits = exp.prepare_data()
trained = exp.train(splits)
exp.quantize(trained, splits)
exp.evaluate(splits, trained)
```

`make test` runs the tests of `model_artifact` with the plain system `python3`;
they fail if it imports anything outside the standard library.
