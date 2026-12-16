"""A labeled set of images as an immutable list of (path, label) samples.

Every operation (filter, subset, dedupe, relabel, split, ...) returns a new dataset pointing at the same files,
nothing is copied on disk. Operations can be chained:

    splits = (KaggleSource(slug).fetch()
              .dedupe(ExactDuplicates(), CosineDuplicates(0.95))
              .split((0.6, 0.2, 0.2), seed=42)
              .remove_leakage(CosineDuplicates(0.95)))
    train_ds = splits.train.to_tf(96, 32, augmentation, shuffle=True)
"""

from __future__ import annotations

import random
import shutil
from collections.abc import Callable, Generator, Iterator, Sequence
from dataclasses import dataclass, field, replace
from pathlib import Path
from typing import TYPE_CHECKING

import numpy as np
import tensorflow as tf
from tensorflow.keras import Sequential

from dataset_helper import similarity
from dataset_helper.commons import is_image
from dataset_helper.features import FeatureStore
from dataset_helper.filters import DuplicateFilter

if TYPE_CHECKING:
    from dataset_helper.split_dataset import SplitDataset

FEATURE_CACHE_NAME = "features.npz"


def _load_image(path: tf.Tensor, image_size: int) -> tf.Tensor:
    """
    Decode an image, crop it to a centered square and resize it to image_size x image_size,
    like image_dataset_from_directory(crop_to_aspect_ratio=True); values stay in 0..255 as float32
    """
    img = tf.io.decode_image(tf.io.read_file(path), channels=3, expand_animations=False)
    shape = tf.shape(img)
    side = tf.minimum(shape[0], shape[1])
    img = tf.image.crop_to_bounding_box(img, (shape[0] - side) // 2, (shape[1] - side) // 2, side, side)
    img = tf.image.resize(img, (image_size, image_size))
    img.set_shape((image_size, image_size, 3))
    return img


@dataclass(frozen=True)
class SimpleDataset:
    """
    name: e.g. "raw", "train", "test"
    paths: image file per sample
    labels: class name per sample
    class_names: all classes of the dataset, sorted; kept by subsets so label indices match across splits
    root: dataset directory, where metadata.json, split.json and the feature cache live
    features: shared cache of hashes and embeddings
    history: operations applied since the dataset was loaded, recorded in split.json / metadata
    """
    name: str
    paths: tuple[Path, ...]
    labels: tuple[str, ...]
    class_names: tuple[str, ...]
    root: Path
    features: FeatureStore = field(repr=False, compare=False)
    history: tuple[dict, ...] = ()

    # ---------------------------------------------------------------- construction

    @classmethod
    def from_dir(cls, directory: Path, name: str | None = None, root: Path | None = None,
                 features: FeatureStore | None = None) -> SimpleDataset:
        """
        Load a directory structured as <directory>/<class>/<image>
        root: dataset directory, defaults to the parent of directory
        """
        if not directory.is_dir():
            raise SystemExit(f"{directory} does not exist.")
        root = root if root is not None else directory.parent
        paths, labels = [], []
        for class_dir in sorted(p for p in directory.iterdir() if p.is_dir()):
            for f in sorted(class_dir.iterdir()):
                if is_image(f):
                    paths.append(f)
                    labels.append(class_dir.name)
        return cls(
            name=name or directory.name,
            paths=tuple(paths),
            labels=tuple(labels),
            class_names=tuple(sorted(set(labels))),
            root=root,
            features=features if features is not None else FeatureStore(root / FEATURE_CACHE_NAME),
        )

    # ---------------------------------------------------------------- chainable operations

    def subset(self, selection: np.ndarray | Sequence[int] | Sequence[bool], name: str | None = None,
               step: dict | None = None) -> SimpleDataset:
        """
        New dataset with the selected samples
        selection: boolean mask or indices
        step: description of the operation, appended to history
        """
        selection = np.asarray(selection)
        idx = np.flatnonzero(selection) if selection.dtype == bool else selection.astype(int)
        return replace(
            self,
            name=name or self.name,
            paths=tuple(self.paths[i] for i in idx),
            labels=tuple(self.labels[i] for i in idx),
            history=self.history + (step,) if step is not None else self.history,
        )

    def filter(self, predicate: Callable[[Path, str], bool], description: str | None = None) -> SimpleDataset:
        """
        Keep the samples for which predicate(path, label) is True
        """
        mask = [predicate(p, l) for p, l in self]
        return self.subset(mask, step={"op": "filter", "description": description,
                                       "removed": len(self) - sum(mask)})

    def dedupe(self, *filters: DuplicateFilter, per_class: bool = False) -> SimpleDataset:
        """
        Remove duplicates with each filter in turn, e.g. dedupe(ExactDuplicates(), CosineDuplicates(0.95))
        per_class: only treat images of the same class as duplicates of each other
        """
        ds = self
        for f in filters:
            if per_class:
                keep = np.zeros(len(ds), dtype=bool)
                for c in ds.class_names:
                    idx = np.flatnonzero(ds.label_array == c)
                    keep[idx] = f.keep_mask(ds.subset(idx))
            else:
                keep = f.keep_mask(ds)
            removed = int(len(ds) - keep.sum())
            print(f"{ds.name}: {f.describe()} removed {removed} of {len(ds)} images")
            ds = ds.subset(keep, step={"op": "dedupe", **f.describe(), "per_class": per_class, "removed": removed})
        return ds

    def relabel(self, mapping: dict[str, str]) -> SimpleDataset:
        """
        Rename classes, e.g. {"nofire": "none"}; several classes mapping to the same name are merged
        """
        labels = tuple(mapping.get(l, l) for l in self.labels)
        class_names = tuple(sorted({mapping.get(c, c) for c in self.class_names}))
        return replace(self, labels=labels, class_names=class_names,
                       history=self.history + ({"op": "relabel", "mapping": mapping},))

    def pipe(self, *steps: Callable[[SimpleDataset], SimpleDataset]) -> SimpleDataset:
        """
        Apply custom steps, each a function dataset -> dataset
        """
        ds = self
        for step in steps:
            ds = step(ds)
        return ds

    def __add__(self, other: SimpleDataset) -> SimpleDataset:
        if self.root != other.root:
            raise ValueError(f"Cannot merge datasets of different roots: {self.root} and {other.root}")
        return replace(
            self,
            name=f"{self.name}+{other.name}",
            paths=self.paths + other.paths,
            labels=self.labels + other.labels,
            class_names=tuple(sorted(set(self.class_names) | set(other.class_names))),
            history=self.history + ({"op": "merge", "other": other.name, "other_history": list(other.history)},),
        )

    def split(self, ratios: tuple[float, float, float], seed: int, stratify: bool = True) -> SplitDataset:
        """
        Split into train, val and test
        ratios: share of train, val and test images, the remainder after train and val goes to test
        seed: seed for the RNG shuffling the images before splitting
        stratify: split every class on its own so all splits have the same class distribution
        """
        from dataset_helper.split_dataset import SplitDataset, SplitSettings

        train_ratio, val_ratio, test_ratio = ratios
        if not np.isclose(train_ratio + val_ratio + test_ratio, 1.0):
            raise ValueError(f"Split ratios {ratios} don't add up to 1")
        if len(self.class_names) < 2:
            raise SystemExit(f"Found {len(self.class_names)} classes in {self.name}, need at least 2.")

        groups = [np.flatnonzero(self.label_array == c) for c in self.class_names] if stratify \
            else [np.arange(len(self))]
        parts = {"train": [], "val": [], "test": []}
        for idx in groups:
            if len(idx) == 0:
                raise ValueError(f"No images found for a class of {self.name}")
            idx = idx.tolist()
            random.Random(seed).shuffle(idx)
            n_train = int(len(idx) * train_ratio)
            n_val = int(len(idx) * val_ratio)
            parts["train"] += idx[:n_train]
            parts["val"] += idx[n_train:n_train + n_val]
            parts["test"] += idx[n_train + n_val:]

        splits = {name: self.subset(sorted(idx), name=name) for name, idx in parts.items()}
        for name, ds in splits.items():
            print(f"{name:<5}: {len(ds)} images {ds.class_counts()}")
        settings = SplitSettings(ratios=tuple(ratios), seed=seed, stratify=stratify, source=self.name,
                                 source_history=self.history)
        return SplitDataset(source=self, settings=settings, **splits)

    # ---------------------------------------------------------------- inspection

    def __len__(self) -> int:
        return len(self.paths)

    def __iter__(self) -> Iterator[tuple[Path, str]]:
        return iter(zip(self.paths, self.labels))

    @property
    def label_array(self) -> np.ndarray:
        return np.array(self.labels)

    @property
    def label_indices(self) -> np.ndarray:
        """
        Label per sample as index into class_names
        """
        index = {c: i for i, c in enumerate(self.class_names)}
        return np.array([index[l] for l in self.labels], dtype=np.int64)

    def class_counts(self) -> dict[str, int]:
        return {c: self.labels.count(c) for c in self.class_names}

    def analyze(self, cosine_threshold: float = similarity.COSINE_THRESHOLD) -> similarity.SimilarityReport:
        """
        Duplicate and diversity report of this dataset alone
        """
        return similarity.compare({self.name: self}, cosine_threshold)

    # ---------------------------------------------------------------- export

    def to_tf(self, image_size: int, batch_size: int, augmentation: Sequential | None = None,
              shuffle: bool = False, seed: int | None = None) -> tf.data.Dataset:
        """
        Batched tf.data pipeline of (images, label indices), images as float32 in 0..255
        augmentation: applied to every batch, only use it for training data
        shuffle: reshuffle the samples every epoch
        """
        ds = tf.data.Dataset.from_tensor_slices(([str(p) for p in self.paths], self.label_indices))
        if shuffle:
            ds = ds.shuffle(len(self), seed=seed, reshuffle_each_iteration=True)
        ds = ds.map(lambda p, y: (_load_image(p, image_size), y), num_parallel_calls=tf.data.AUTOTUNE)
        ds = ds.batch(batch_size)
        if augmentation is not None:
            ds = ds.map(lambda x, y: (augmentation(x, training=True), y), num_parallel_calls=tf.data.AUTOTUNE)
        return ds.prefetch(tf.data.AUTOTUNE)

    def to_numpy(self, image_size: int) -> tuple[np.ndarray, np.ndarray]:
        """
        All images and label indices in memory, e.g. for evaluation
        returns: images (n, image_size, image_size, 3) float32 in 0..255, label indices (n,)
        """
        images = np.concatenate([x.numpy() for x, _ in self.to_tf(image_size, 256)]) if len(self) \
            else np.empty((0, image_size, image_size, 3), np.float32)
        return images, self.label_indices

    def representative(self, image_size: int, num_samples: int, seed: int | None = None) -> Generator[list[tf.Tensor]]:
        """
        Random sample of images for int8 quantization calibration, one [image batch of 1] per step
        """
        idx = list(range(len(self)))
        random.Random(seed).shuffle(idx)
        sample = self.subset(idx[:num_samples])
        for images, _ in sample.to_tf(image_size, 1):
            yield [tf.cast(images, tf.float32)]

    def materialize(self, out_dir: Path, copy: bool = True) -> Path:
        """
        Write the dataset as <out_dir>/<class>/<image>, e.g. for tools that need a directory
        out_dir is recreated on every call
        copy: if True files are copied, if False symlinks are created
        """
        if out_dir.exists():
            shutil.rmtree(out_dir)
        for path, label in self:
            dst = out_dir / label / path.name
            dst.parent.mkdir(parents=True, exist_ok=True)
            if copy:
                shutil.copy2(path, dst)
            else:
                dst.symlink_to(path.resolve())
        return out_dir
