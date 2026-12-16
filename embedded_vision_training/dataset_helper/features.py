"""Per-image features used for duplicate filtering and the similarity report, cached per dataset.

Every image is described in three ways:
  * a SHA-256 hash of the file bytes for exact file duplicates
  * a difference hash (dHash) on a hash_size x hash_size grid for exact / near-exact duplicates
  * an embedding from an ImageNet-pretrained MobileNetV2 for semantic similarity

dHashes and embeddings are keyed by the file's SHA-256, so every dataset derived from the same images
(filtered, split, ...) shares them and each image is embedded once. The cache is an .npz file next to the dataset.
"""

import hashlib
from pathlib import Path

import numpy as np
import tensorflow as tf
from PIL import Image

EMBEDDING_MODEL = "MobileNetV2/imagenet"
EMBEDDING_IMAGE_SIZE = 224
EMBEDDING_BATCH_SIZE = 64
HASH_SCALE = 0.1  # hash grid side relative to the image side, e.g. 512x512 -> 51x51


def file_hashes(paths: list[Path]) -> list[str]:
    """
    SHA-256 hex digest of the raw file bytes per image
    """
    hashes = []
    for path in paths:
        with open(path, "rb") as f:
            hashes.append(hashlib.file_digest(f, "sha256").hexdigest())
    return hashes


def hash_size_for(path: Path, scale: float = HASH_SCALE) -> int:
    """
    Hash grid side for a dataset, scale x the shorter side of the given image
    """
    with Image.open(path) as img:
        return max(2, round(min(img.size) * scale))


def difference_hashes(paths: list[Path], hash_size: int) -> np.ndarray:
    """
    Compute a difference hash per image on a hash_size x hash_size grayscale grid,
    comparing each pixel to its right neighbour -> hash_size * (hash_size - 1) bits
    returns: hashes packed into uint64 words, shape (n_images, n_words)
    """
    n_bits = hash_size * (hash_size - 1)
    n_bytes = -(-n_bits // 64) * 8  # pad to whole uint64 words
    hashes = np.zeros((len(paths), n_bytes), dtype=np.uint8)
    for i, path in enumerate(paths):
        with Image.open(path) as img:
            pixels = np.asarray(img.convert("L").resize((hash_size, hash_size), Image.Resampling.LANCZOS))
        bits = (pixels[:, 1:] > pixels[:, :-1]).flatten()
        packed = np.packbits(bits)
        hashes[i, :len(packed)] = packed
    return hashes.view(np.uint64)


def _load_image(path: tf.Tensor) -> tf.Tensor:
    img = tf.io.decode_image(tf.io.read_file(path), channels=3, expand_animations=False)
    img = tf.image.resize(img, (EMBEDDING_IMAGE_SIZE, EMBEDDING_IMAGE_SIZE))
    return tf.keras.applications.mobilenet_v2.preprocess_input(img)


def _embed_images(paths: list[Path], model: tf.keras.Model) -> np.ndarray:
    """
    Embed images with a pretrained feature extractor
    returns: L2-normalized embeddings, shape (n_images, n_features)
    """
    ds = (tf.data.Dataset.from_tensor_slices([str(p) for p in paths])
          .map(_load_image, num_parallel_calls=tf.data.AUTOTUNE)
          .batch(EMBEDDING_BATCH_SIZE)
          .prefetch(tf.data.AUTOTUNE))
    features = model.predict(ds, verbose=0)
    return features / np.linalg.norm(features, axis=1, keepdims=True)


def _feature_extractor() -> tf.keras.Model:
    return tf.keras.applications.MobileNetV2(include_top=False, pooling="avg", weights="imagenet",
                                             input_shape=(EMBEDDING_IMAGE_SIZE, EMBEDDING_IMAGE_SIZE, 3))


class FeatureStore:
    """
    Lazily computed, cached features of image files
    cache_path: .npz file to persist the features to, None to keep them in memory only
    """

    def __init__(self, cache_path: Path | None = None):
        self.cache_path = cache_path
        self._sha: dict[str, tuple[int, int, str]] = {}  # resolved path -> (size, mtime_ns, sha256)
        self._embeddings: dict[str, np.ndarray] = {}  # sha256 -> embedding
        self._dhashes: dict[int, dict[str, np.ndarray]] = {}  # hash_size -> sha256 -> hash words
        self._model: tf.keras.Model | None = None
        if cache_path is not None and cache_path.is_file():
            self._load()

    def sha256(self, paths: list[Path]) -> list[str]:
        """
        SHA-256 per file, recomputed only for files that changed size or modification time
        """
        result, missing = [], []
        for path in paths:
            key, stat = str(path.resolve()), path.stat()
            cached = self._sha.get(key)
            if cached is None or cached[:2] != (stat.st_size, stat.st_mtime_ns):
                missing.append((key, path, stat))
        if missing:
            print(f"hashing {len(missing)} files")
            for (key, _, stat), h in zip(missing, file_hashes([p for _, p, _ in missing])):
                self._sha[key] = (stat.st_size, stat.st_mtime_ns, h)
            self._save()
        for path in paths:
            result.append(self._sha[str(path.resolve())][2])
        return result

    def dhashes(self, paths: list[Path], hash_size: int) -> np.ndarray:
        """
        Difference hashes, shape (n_images, n_words), see difference_hashes
        """
        by_sha = self._dhashes.setdefault(hash_size, {})
        shas = self.sha256(paths)
        missing = {s: p for s, p in zip(shas, paths) if s not in by_sha}
        if missing:
            print(f"computing {hash_size}x{hash_size} difference hashes of {len(missing)} images")
            by_sha.update(zip(missing, difference_hashes(list(missing.values()), hash_size)))
            self._save()
        return np.stack([by_sha[s] for s in shas]) if shas else np.empty((0, 0), dtype=np.uint64)

    def embeddings(self, paths: list[Path]) -> np.ndarray:
        """
        L2-normalized MobileNetV2 embeddings, shape (n_images, n_features)
        """
        shas = self.sha256(paths)
        missing = {s: p for s, p in zip(shas, paths) if s not in self._embeddings}
        if missing:
            print(f"embedding {len(missing)} images")
            if self._model is None:
                self._model = _feature_extractor()
            self._embeddings.update(zip(missing, _embed_images(list(missing.values()), self._model)))
            self._save()
        return np.stack([self._embeddings[s] for s in shas]) if shas else np.empty((0, 0), dtype=np.float32)

    def _load(self):
        with np.load(self.cache_path) as data:
            self._sha = {p: (int(size), int(mtime), str(h)) for p, size, mtime, h in
                         zip(data["sha_paths"], data["sha_sizes"], data["sha_mtimes"], data["sha_values"])}
            self._embeddings = dict(zip(data["emb_keys"].tolist(), data["emb"]))
            for name in data.files:
                if name.startswith("dhash_keys_"):
                    size = int(name.removeprefix("dhash_keys_"))
                    self._dhashes[size] = dict(zip(data[name].tolist(), data[f"dhash_{size}"]))

    def _save(self):
        if self.cache_path is None:
            return
        self.cache_path.parent.mkdir(parents=True, exist_ok=True)
        arrays = {
            "sha_paths": np.array(list(self._sha), dtype=str),
            "sha_sizes": np.array([v[0] for v in self._sha.values()], dtype=np.int64),
            "sha_mtimes": np.array([v[1] for v in self._sha.values()], dtype=np.int64),
            "sha_values": np.array([v[2] for v in self._sha.values()], dtype=str),
            "emb_keys": np.array(list(self._embeddings), dtype=str),
            "emb": np.stack(list(self._embeddings.values())) if self._embeddings else np.empty((0, 0), np.float32),
        }
        for size, by_sha in self._dhashes.items():
            arrays[f"dhash_keys_{size}"] = np.array(list(by_sha), dtype=str)
            arrays[f"dhash_{size}"] = np.stack(list(by_sha.values()))
        # write to a temp file first so an interrupted run never leaves a broken cache
        tmp = self.cache_path.with_name(self.cache_path.name + ".tmp.npz")
        np.savez(tmp, **arrays)
        tmp.replace(self.cache_path)
