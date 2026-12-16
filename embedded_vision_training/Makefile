# Dependencies and the Python version (see .python-version) are managed by uv;
# `uv run` syncs .venv against uv.lock before each command.
RUN := uv run cli.py

# Defaults live in config.py; set any of these to override them,
# e.g. `make train EPOCHS=5 SLUG=owner/other-dataset`.
SLUG          ?=
NAME          ?=
IMAGE_SIZE    ?=
CHANNELS      ?=
EPOCHS        ?=
BATCH_SIZE    ?=
LEARNING_RATE ?=
TAG           ?=
# evaluate_device: serial port of the board (found automatically if there's only one), number of random test
# images (default 100, 0 for all), seed of the random subset (printed every run, repeats the same images)
PORT          ?=
SAMPLES       ?=
SEED          ?=

DATA_ARGS  := $(if $(SLUG),--slug $(SLUG)) $(if $(NAME),--name $(NAME))
MODEL_ARGS := $(if $(IMAGE_SIZE),--image-size $(IMAGE_SIZE)) $(if $(CHANNELS),--channels $(CHANNELS))
TRAIN_ARGS := $(MODEL_ARGS) $(if $(EPOCHS),--epochs $(EPOCHS)) $(if $(BATCH_SIZE),--batch-size $(BATCH_SIZE)) \
              $(if $(LEARNING_RATE),--learning-rate $(LEARNING_RATE)) $(if $(TAG),--tag "$(TAG)")

.PHONY: venv download prepare train evaluate evaluate_device similarity pipeline test

venv:
	uv sync

download:
	$(RUN) --mode download $(DATA_ARGS)

prepare:
	$(RUN) --mode split $(DATA_ARGS)

# Trains the keras model only; `pipeline` also quantizes it to .tflite.
train:
	$(RUN) --mode train $(DATA_ARGS) $(TRAIN_ARGS)

# Evaluates the .keras and .tflite model, whichever exist; image size and labels come from models/<name>.json.
evaluate:
	$(RUN) --mode eval $(DATA_ARGS) $(MODEL_ARGS) $(if $(TAG),--tag "$(TAG)")

# Classifies a random subset of the test set on the vision_controller (`infer_b64` over the serial console) and
# compares it to the .tflite model; flash the firmware with this model and close `idf.py monitor` first.
# An interrupted run continues with the same SEED.
evaluate_device:
	$(RUN) --mode device $(DATA_ARGS) $(if $(PORT),--port $(PORT)) $(if $(SAMPLES),--samples $(SAMPLES)) \
		$(if $(SEED),--seed $(SEED)) $(if $(TAG),--tag "$(TAG)")

similarity:
	$(RUN) --mode similarity $(DATA_ARGS) --export-duplicates --splits raw

# Download + split, train, int8-quantize to .tflite and evaluate. The C export of the
# model happens in the vision_controller build (components/cnn/CMakeLists.txt).
pipeline:
	$(RUN) --mode full $(DATA_ARGS) $(TRAIN_ARGS)

# Plain python3 on purpose: model_artifact has to work without the venv.
test:
	python3 -m unittest discover -s tests -t .
