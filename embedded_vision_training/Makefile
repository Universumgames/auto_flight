# Dependencies and the Python version (see .python-version) are managed by uv;
# `uv run` syncs .venv against uv.lock before each command.
RUN := uv run cli.py

# Override on the command line, e.g. `make train EPOCHS=5 SLUG=owner/other-dataset`.
SLUG          ?= warcoder/flamevision-dataset-for-wildfire-classification
IMAGE_SIZE    ?= 96
CHANNELS      ?= 3
EPOCHS        ?= 20
BATCH_SIZE    ?= 32
LEARNING_RATE ?= 1e-3

TRAIN_ARGS := --image-size $(IMAGE_SIZE) --channels $(CHANNELS) --epochs $(EPOCHS) \
              --batch-size $(BATCH_SIZE) --learning-rate $(LEARNING_RATE)

.PHONY: venv download prepare train evaluate similarity pipeline

venv:
	uv sync

download:
	$(RUN) --mode download --slug $(SLUG)

prepare:
	$(RUN) --mode split --slug $(SLUG)

# Trains the keras model only; `pipeline` also quantizes it to .tflite.
train:
	$(RUN) --mode train --slug $(SLUG) $(TRAIN_ARGS)

# Evaluates the .tflite model, so run `pipeline` first.
evaluate:
	$(RUN) --mode eval --slug $(SLUG) --image-size $(IMAGE_SIZE)

similarity:
	$(RUN) --mode similarity --slug $(SLUG) --export-duplicates --splits raw

# Download + split, train, int8-quantize to .tflite and evaluate. The C export of the
# model happens in the vision_controller build (components/cnn/CMakeLists.txt).
pipeline:
	$(RUN) --mode full --slug $(SLUG) $(TRAIN_ARGS)
