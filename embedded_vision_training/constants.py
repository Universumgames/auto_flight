from pathlib import Path

ROOT_DIR = Path(__file__).parent
MODELS_DIR = ROOT_DIR / "models"
HISTORY_DIR = MODELS_DIR / "histories"
EVALUATIONS_DIR = MODELS_DIR / "evaluations"
DATASETS_DIR = ROOT_DIR / "datasets"
TRAIN_METADATA_DIR = MODELS_DIR / "metadata"
TRAIN_VAL_TEST_SPLIT = (0.6, 0.2, 0.2)
SPLIT_SEED = 42
DUPLICATE_COSINE_THRESHOLD = 0.99  # embedding similarity above which two images count as near-duplicates
DUPLICATE_HASH_THRESHOLD = 0.08  # max share of differing dHash bits for two images to count as near-duplicates
