# Dependencies and the Python version (see .python-version) are managed by uv;
# `uv run` syncs .venv against uv.lock before each command.
RUN := uv run cli.py

.PHONY: venv download prepare train convert export evaluate pipeline clean

venv:
	uv sync

download:
	$(RUN) --mode download --slug warcoder/flamevision-dataset-for-wildfire-classification

prepare:
	$(RUN) --mode split --slug warcoder/flamevision-dataset-for-wildfire-classification

train:
	$(RUN) train.py

convert:
	$(RUN) -m model_helper.modelConverter

export:
	$(RUN) model_helper/cExport.py

evaluate:
	$(RUN) evaluate.py

similarity:
	$(RUN) --mode similarity --slug warcoder/flamevision-dataset-for-wildfire-classification --export-duplicates --splits raw

# Full pipeline, assuming data/raw/<class>/*.jpg is already populated.
pipeline: prepare train convert evaluate export


