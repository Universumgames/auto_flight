"""Duplicate filters for SimpleDataset.dedupe and SplitDataset.remove_leakage.

A filter answers two questions about a dataset:
  * keep_mask(ds): which images to keep so that no two kept images are duplicates of each other.
    Images are processed in dataset order, an image is dropped if it duplicates an already kept one.
  * duplicate_mask(reference, ds): which images of ds duplicate any image of reference (train <-> test leakage)
"""

from __future__ import annotations

from typing import TYPE_CHECKING, Protocol

import numpy as np

from constants import DUPLICATE_COSINE_THRESHOLD, DUPLICATE_HASH_THRESHOLD
from dataset_helper.features import hash_size_for
from dataset_helper.similarity import HASH_CHUNK_SIZE, _hamming, greedy_keep, min_hamming_distances, \
    nearest_neighbours

if TYPE_CHECKING:
    from dataset_helper.dataset import SimpleDataset


class DuplicateFilter(Protocol):
    def keep_mask(self, ds: SimpleDataset) -> np.ndarray: ...

    def duplicate_mask(self, reference: SimpleDataset, ds: SimpleDataset) -> np.ndarray: ...

    def describe(self) -> dict: ...


class ExactDuplicates:
    """
    Byte-identical files, compared by their SHA-256
    """

    def keep_mask(self, ds: SimpleDataset) -> np.ndarray:
        seen = set()
        keep = np.zeros(len(ds), dtype=bool)
        for i, h in enumerate(ds.features.sha256(list(ds.paths))):
            keep[i] = h not in seen
            seen.add(h)
        return keep

    def duplicate_mask(self, reference: SimpleDataset, ds: SimpleDataset) -> np.ndarray:
        ref = set(reference.features.sha256(list(reference.paths)))
        return np.array([h in ref for h in ds.features.sha256(list(ds.paths))], dtype=bool)

    def describe(self) -> dict:
        return {"filter": "exact"}


class HashDuplicates:
    """
    Near-exact duplicates whose difference hashes differ in at most threshold of their bits
    hash_size: hash grid side, None to derive it from the first image like the similarity report
    """

    def __init__(self, threshold: float = DUPLICATE_HASH_THRESHOLD, hash_size: int | None = None):
        self.threshold = threshold
        self.hash_size = hash_size

    def _hashes(self, ds: SimpleDataset, hash_size: int) -> np.ndarray:
        return ds.features.dhashes(list(ds.paths), hash_size)

    def _size_and_bits(self, ds: SimpleDataset) -> tuple[int, int]:
        size = self.hash_size or hash_size_for(ds.paths[0])
        return size, int(size * (size - 1) * self.threshold)

    def keep_mask(self, ds: SimpleDataset) -> np.ndarray:
        if len(ds) == 0:
            return np.ones(0, dtype=bool)
        size, max_bits = self._size_and_bits(ds)
        hashes = self._hashes(ds, size)
        keep = np.ones(len(hashes), dtype=bool)
        for start in range(0, len(hashes), HASH_CHUNK_SIZE):
            dist = _hamming(hashes[start:start + HASH_CHUNK_SIZE], hashes)
            for row, d in enumerate(dist):
                i = start + row
                if not keep[i]:
                    continue
                # drop every later hash that duplicates this kept one
                duplicates = d <= max_bits
                duplicates[:i + 1] = False
                keep[duplicates] = False
        return keep

    def duplicate_mask(self, reference: SimpleDataset, ds: SimpleDataset) -> np.ndarray:
        if len(ds) == 0 or len(reference) == 0:
            return np.zeros(len(ds), dtype=bool)
        size, max_bits = self._size_and_bits(reference)
        return min_hamming_distances(self._hashes(reference, size), self._hashes(ds, size)) <= max_bits

    def describe(self) -> dict:
        return {"filter": "hash", "threshold": self.threshold, "hash_size": self.hash_size}


class CosineDuplicates:
    """
    Semantic near-duplicates whose embeddings have a cosine similarity greater than threshold
    """

    def __init__(self, threshold: float = DUPLICATE_COSINE_THRESHOLD):
        self.threshold = threshold

    def keep_mask(self, ds: SimpleDataset) -> np.ndarray:
        if len(ds) == 0:
            return np.ones(0, dtype=bool)
        return greedy_keep(ds.features.embeddings(list(ds.paths)), self.threshold)

    def duplicate_mask(self, reference: SimpleDataset, ds: SimpleDataset) -> np.ndarray:
        if len(ds) == 0 or len(reference) == 0:
            return np.zeros(len(ds), dtype=bool)
        sims, _ = nearest_neighbours(reference.features.embeddings(list(reference.paths)),
                                     ds.features.embeddings(list(ds.paths)))
        return sims > self.threshold

    def describe(self) -> dict:
        return {"filter": "cosine", "threshold": self.threshold}
