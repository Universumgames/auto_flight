"""Measure how similar dataset splits are to each other and how diverse each split is.

Works on any set of datasets, e.g. the train/val/test splits of a SplitDataset or only the raw SimpleDataset.
Images are compared by their file hash, difference hash and embedding, see features.py.

Per split pair (e.g. train vs. test):
  * exact duplicates: images in B whose file is byte-identical to a file in A
  * near-duplicates: share of images in B whose hash differs in at most HASH_THRESHOLD of its bits from an image in A
  * nearest-neighbour cosine similarity of each B image to its closest A image
  * Fréchet distance between the embedding distributions (FID-style, lower = more similar)
  * domain classifier ROC-AUC: ~0.5 = splits indistinguishable, ~1.0 = distribution shift
  * Jensen-Shannon distance between the class distributions
Per split (and per class within each split):
  * class counts, mean pairwise cosine similarity (higher = less diverse)
  * groups of byte-identical files, hash near-duplicate pairs, images with a hash / cosine near-duplicate
  * images CosineDuplicates would remove, near-duplicates with a different label, most similar pairs
"""

from __future__ import annotations

import csv
import json
import shutil
from dataclasses import asdict, dataclass, field
from datetime import datetime
from itertools import combinations
from pathlib import Path
from typing import TYPE_CHECKING

import numpy as np
from scipy import linalg
from scipy.spatial.distance import jensenshannon
from sklearn.linear_model import LogisticRegression
from sklearn.model_selection import cross_val_score

from constants import DUPLICATE_COSINE_THRESHOLD, DUPLICATE_HASH_THRESHOLD
from dataset_helper.features import EMBEDDING_IMAGE_SIZE, EMBEDDING_MODEL, hash_size_for

if TYPE_CHECKING:
    from dataset_helper.dataset import SimpleDataset

HASH_THRESHOLD = DUPLICATE_HASH_THRESHOLD  # max share of differing hash bits to count as near-duplicate
COSINE_THRESHOLD = DUPLICATE_COSINE_THRESHOLD  # nearest-neighbour similarity to count as near-duplicate
NUM_EXAMPLES = 10  # most similar cross-split pairs listed in the report
CHUNK_SIZE = 1024
HASH_CHUNK_SIZE = 64  # hash distances need n_chunk x n_images x n_words memory
SEED = 0


# ---------------------------------------------------------------- data

@dataclass
class SplitData:
    """
    Images of one dataset and their features
    """
    paths: list[Path]
    labels: list[str]
    file_hashes: list[str]  # SHA-256 per image
    hashes: np.ndarray  # dHash packed into uint64 words, shape (n_images, n_words)
    features: np.ndarray  # L2-normalized embeddings, shape (n_images, n_features)

    @classmethod
    def of(cls, ds: SimpleDataset, hash_size: int) -> SplitData:
        paths = list(ds.paths)
        return cls(paths, list(ds.labels), ds.features.sha256(paths), ds.features.dhashes(paths, hash_size),
                   ds.features.embeddings(paths))


@dataclass
class ImagePair:
    a: str
    b: str
    cosine: float


@dataclass
class FileDuplicate:
    """
    A file in split b and its byte-identical copies in split a
    """
    b: str
    a: list[str]


@dataclass
class DuplicateStats:
    n_images: int
    file_duplicate_images: int  # files that could be removed while keeping one copy of each
    hash_duplicate_pairs: int
    hash_duplicate_image_fraction: float
    nn_cosine_mean: float
    nn_cosine_median: float
    cosine_duplicate_image_fraction: float
    filter_removed: int
    filter_removed_fraction: float
    mean_pairwise_cosine: float


@dataclass
class SplitStats(DuplicateStats):
    class_counts: dict[str, int]
    file_duplicate_groups: list[list[str]]
    file_duplicate_mixed_label_groups: int
    cosine_duplicate_other_label: int
    most_similar_pairs: list[ImagePair]
    classes: dict[str, DuplicateStats]


@dataclass
class PairComparison:
    a: str
    b: str
    file_duplicate_fraction: float
    file_duplicate_count: int
    hash_duplicate_fraction: float
    hash_duplicate_count: int
    nn_cosine_mean: float
    nn_cosine_median: float
    nn_cosine_p95: float
    nn_cosine_duplicate_fraction: float
    frechet_distance: float
    domain_classifier_auc: float
    class_js_distance: float
    most_similar_pairs: list[ImagePair]
    file_duplicates: list[FileDuplicate]


@dataclass
class ReportSettings:
    embedding_model: str
    embedding_image_size: int
    hash_size: int
    hash_bits: int
    hash_threshold_bits: int
    cosine_threshold: float


@dataclass
class SimilarityReport:
    timestamp: str
    dataset: str
    settings: ReportSettings
    class_names: list[str]
    file_duplicate_groups: list[list[str]]  # byte-identical files across all splits
    splits: dict[str, SplitStats] = field(default_factory=dict)
    pairs: list[PairComparison] = field(default_factory=list)

    def print_report(self):
        st = self.settings
        print(f"\nDataset similarity: {self.dataset}")
        print(f"hash: {st.hash_size}x{st.hash_size} grid, {st.hash_bits} bits, "
              f"near-duplicate <= {st.hash_threshold_bits} differing bits")
        print(f"near-duplicate: cosine > {st.cosine_threshold}\n")
        header = (f"{'split/class':<16}{'images':>8}{'file dup':>10}{'hash pairs':>12}{'hash dup':>10}"
                  f"{'nn cos':>8}{'cos dup':>9}{'filtered':>11}{'mean cos':>9}")
        print(header)

        def row(name: str, s: DuplicateStats) -> str:
            return (f"{name:<16}{s.n_images:>8}{s.file_duplicate_images:>10}{s.hash_duplicate_pairs:>12}"
                    f"{s.hash_duplicate_image_fraction:>10.1%}{s.nn_cosine_mean:>8.3f}"
                    f"{s.cosine_duplicate_image_fraction:>9.1%}"
                    f"{s.filter_removed:>5} ({s.filter_removed_fraction:>3.0%}){s.mean_pairwise_cosine:>9.3f}")

        for name, s in self.splits.items():
            print(row(name, s))
            for c, cs in s.classes.items():
                print(row(f"  {c}", cs))
        print("\nfile dup: byte-identical copies that could be removed  hash pairs: near-duplicate hash pairs")
        print("hash dup / cos dup: share of images with a near-duplicate  nn cos: mean similarity to the closest other image")
        print("filtered: images CosineDuplicates removes (per class rows match dedupe(..., per_class=True))")
        for name, s in self.splits.items():
            print(f"{name}: {s.file_duplicate_mixed_label_groups} identical-file groups with mixed labels, "
                  f"{s.cosine_duplicate_other_label} images whose near-duplicate has another label")

        if not self.pairs:
            return
        print(f"\n{'pair':<14}{'file dup':>9}{'hash dup':>9}{'nn cos':>8}{'cos dup':>9}{'FD':>8}{'dom AUC':>9}{'class JS':>10}")
        for p in self.pairs:
            print(f"{p.a + '->' + p.b:<14}{p.file_duplicate_fraction:>9.1%}{p.hash_duplicate_fraction:>9.1%}{p.nn_cosine_mean:>8.3f}"
                  f"{p.nn_cosine_duplicate_fraction:>9.1%}{p.frechet_distance:>8.3f}"
                  f"{p.domain_classifier_auc:>9.3f}{p.class_js_distance:>10.3f}")
        print("\nfile dup / hash dup / cos dup (pairs): share of the second split's images with an exact / near-duplicate "
              "in the first split")

    def save(self, out_dir: Path, name: str) -> Path:
        out_dir.mkdir(parents=True, exist_ok=True)
        path = out_dir / f"{name}.{'-'.join(self.splits)}.similarity.json"
        path.write_text(json.dumps(asdict(self), indent=2))
        return path

    def export_file_duplicates(self, out_dir: Path) -> Path:
        """
        Copy every group of byte-identical files into out_dir for manual inspection.
        All files of a group share one name with a numbering postfix, e.g. dup_0001_1.png, dup_0001_2.png;
        index.csv maps each copy back to its original path.
        out_dir is recreated on every call, the original dataset is not modified.
        """
        if out_dir.exists():
            shutil.rmtree(out_dir)
        out_dir.mkdir(parents=True)
        with open(out_dir / "index.csv", "w", newline="") as f:
            writer = csv.writer(f)
            writer.writerow(["group", "file", "source"])
            for g, group in enumerate(self.file_duplicate_groups, start=1):
                for n, src in enumerate(group, start=1):
                    src = Path(src)
                    dst = out_dir / f"dup_{g:04d}_{n}{src.suffix}"
                    shutil.copy2(src, dst)
                    writer.writerow([g, dst.name, src.relative_to(self.dataset)])
        return out_dir

    def summary(self, report_path: Path, duplicates_dir: Path | None = None) -> dict:
        """
        Key numbers of the report for the dataset's metadata.json: the scores of the printed tables,
        the duplicate counts and where the full report and exported duplicates are
        duplicates_dir: directory export_file_duplicates copied the identical files to, None if they were not exported
        """
        def split_summary(s: DuplicateStats) -> dict:
            return {
                "n_images": s.n_images,
                "file_duplicate_images": s.file_duplicate_images,
                "hash_duplicate_pairs": s.hash_duplicate_pairs,
                "hash_duplicate_image_fraction": s.hash_duplicate_image_fraction,
                "nn_cosine_mean": s.nn_cosine_mean,
                "cosine_duplicate_image_fraction": s.cosine_duplicate_image_fraction,
                "filter_removed": s.filter_removed,
                "filter_removed_fraction": s.filter_removed_fraction,
                "mean_pairwise_cosine": s.mean_pairwise_cosine,
            }

        return {
            "timestamp": self.timestamp,
            "report": str(report_path),
            "duplicates_dir": str(duplicates_dir) if duplicates_dir is not None else None,
            "settings": asdict(self.settings),
            "file_duplicate_groups": len(self.file_duplicate_groups),
            "file_duplicate_images": sum(len(g) - 1 for g in self.file_duplicate_groups),
            "splits": {
                name: {
                    **split_summary(s),
                    "file_duplicate_mixed_label_groups": s.file_duplicate_mixed_label_groups,
                    "cosine_duplicate_other_label": s.cosine_duplicate_other_label,
                    "classes": {c: split_summary(cs) for c, cs in s.classes.items()},
                } for name, s in self.splits.items()
            },
            "pairs": [
                {
                    "a": p.a,
                    "b": p.b,
                    "file_duplicate_fraction": p.file_duplicate_fraction,
                    "file_duplicate_count": p.file_duplicate_count,
                    "hash_duplicate_fraction": p.hash_duplicate_fraction,
                    "hash_duplicate_count": p.hash_duplicate_count,
                    "nn_cosine_mean": p.nn_cosine_mean,
                    "nn_cosine_duplicate_fraction": p.nn_cosine_duplicate_fraction,
                    "frechet_distance": p.frechet_distance,
                    "domain_classifier_auc": p.domain_classifier_auc,
                    "class_js_distance": p.class_js_distance,
                } for p in self.pairs
            ],
        }


# ---------------------------------------------------------------- metrics

def _hamming(chunk: np.ndarray, hashes: np.ndarray) -> np.ndarray:
    """
    Hamming distances between every hash of chunk and every hash of hashes, shape (len(chunk), len(hashes))
    """
    return np.bitwise_count(chunk[:, None, :] ^ hashes[None, :, :]).sum(axis=2, dtype=np.int64)


def min_hamming_distances(a: np.ndarray, b: np.ndarray, exclude_self: bool = False) -> np.ndarray:
    """
    For every hash in b the smallest hamming distance to any hash in a
    exclude_self: a and b are the same array, ignore the distance of a hash to itself
    """
    result = np.empty(len(b), dtype=np.int64)
    for start in range(0, len(b), HASH_CHUNK_SIZE):
        chunk = b[start:start + HASH_CHUNK_SIZE]
        dist = _hamming(chunk, a)
        if exclude_self:
            idx = np.arange(len(chunk))
            dist[idx, start + idx] = np.iinfo(np.int64).max
        result[start:start + HASH_CHUNK_SIZE] = dist.min(axis=1)
    return result


def count_duplicate_pairs(hashes: np.ndarray, threshold: int) -> int:
    """
    Number of unordered image pairs within one split whose hashes differ in at most threshold bits
    """
    count = 0
    for start in range(0, len(hashes), HASH_CHUNK_SIZE):
        chunk = hashes[start:start + HASH_CHUNK_SIZE]
        dist = _hamming(chunk, hashes)
        # only count pairs (i, j) with j > i
        upper = np.arange(len(hashes))[None, :] > (start + np.arange(len(chunk)))[:, None]
        count += int(np.count_nonzero((dist <= threshold) & upper))
    return count


def nearest_neighbours(a: np.ndarray, b: np.ndarray, exclude_self: bool = False) -> tuple[np.ndarray, np.ndarray]:
    """
    For every embedding in b the cosine similarity and index of its closest embedding in a
    exclude_self: a and b are the same array, ignore the similarity of an embedding to itself
    """
    sims = np.empty(len(b), dtype=np.float32)
    idxs = np.empty(len(b), dtype=np.int64)
    for start in range(0, len(b), CHUNK_SIZE):
        s = b[start:start + CHUNK_SIZE] @ a.T
        if exclude_self:
            idx = np.arange(len(s))
            s[idx, start + idx] = -np.inf
        idxs[start:start + CHUNK_SIZE] = s.argmax(axis=1)
        sims[start:start + CHUNK_SIZE] = s.max(axis=1)
    return sims, idxs


def frechet_distance(a: np.ndarray, b: np.ndarray, eps: float = 1e-6) -> float:
    """
    Fréchet distance between Gaussians fitted to two embedding sets (the metric behind FID)
    """
    mu1, mu2 = a.mean(axis=0), b.mean(axis=0)
    s1, s2 = np.cov(a, rowvar=False), np.cov(b, rowvar=False)
    covmean = linalg.sqrtm(s1 @ s2)
    if not np.isfinite(covmean).all():
        # singular product (fewer samples than features), regularize the diagonal
        offset = np.eye(s1.shape[0]) * eps
        covmean = linalg.sqrtm((s1 + offset) @ (s2 + offset))
    return float(np.sum((mu1 - mu2) ** 2) + np.trace(s1 + s2 - 2 * covmean.real))


def domain_classifier_auc(a: np.ndarray, b: np.ndarray, folds: int = 5) -> float:
    """
    Cross-validated ROC-AUC of a linear classifier trained to tell embeddings of a from b
    """
    x = np.concatenate([a, b])
    y = np.concatenate([np.zeros(len(a)), np.ones(len(b))])
    clf = LogisticRegression(max_iter=1000, class_weight="balanced")
    return float(cross_val_score(clf, x, y, cv=folds, scoring="roc_auc").mean())


def greedy_keep(features: np.ndarray, threshold: float) -> np.ndarray:
    """
    Keep mask of a greedy near-duplicate filter: in the given order an embedding is kept unless its cosine
    similarity to an already kept one is greater than threshold
    """
    keep = np.ones(len(features), dtype=bool)
    for start in range(0, len(features), CHUNK_SIZE):
        sims = features[start:start + CHUNK_SIZE] @ features.T
        for row, sim in enumerate(sims):
            i = start + row
            if not keep[i]:
                continue
            # drop every later embedding that duplicates this kept one
            duplicates = sim > threshold
            duplicates[:i + 1] = False
            keep[duplicates] = False
    return keep


def mean_pairwise_similarity(features: np.ndarray, max_samples: int = 2000) -> float:
    """
    Mean cosine similarity between all distinct image pairs of a split (sampled for large splits)
    """
    if len(features) < 2:
        return float("nan")
    if len(features) > max_samples:
        features = features[np.random.default_rng(SEED).choice(len(features), max_samples, replace=False)]
    s = features @ features.T
    n = len(features)
    return float((s.sum() - np.trace(s)) / (n * (n - 1)))


def file_duplicate_groups(paths: list[Path], hashes: list[str]) -> list[list[str]]:
    """
    Groups of byte-identical files within one split, only groups with more than one file
    """
    groups = {}
    for path, h in zip(paths, hashes):
        groups.setdefault(h, []).append(str(path))
    return [g for g in groups.values() if len(g) > 1]


def cross_file_duplicates(a_paths: list[Path], a_hashes: list[str],
                          b_paths: list[Path], b_hashes: list[str]) -> list[FileDuplicate]:
    """
    Every file in b that is byte-identical to at least one file in a, together with its copies in a
    """
    a_by_hash = {}
    for path, h in zip(a_paths, a_hashes):
        a_by_hash.setdefault(h, []).append(str(path))
    return [FileDuplicate(b=str(path), a=a_by_hash[h]) for path, h in zip(b_paths, b_hashes) if h in a_by_hash]


def class_distribution(labels: list[str], class_names: list[str]) -> np.ndarray:
    counts = np.array([labels.count(c) for c in class_names], dtype=np.float64)
    return counts / counts.sum()


# ---------------------------------------------------------------- report

def _duplicate_stats(paths: list[Path], file_hashes_: list[str], hashes: np.ndarray, features: np.ndarray,
                     hash_threshold: int, cosine_threshold: float) -> DuplicateStats:
    """
    Exact, hash and cosine duplicate statistics within one set of images
    """
    n = len(paths)
    file_groups = file_duplicate_groups(paths, file_hashes_)
    hamming = min_hamming_distances(hashes, hashes, exclude_self=True) if n > 1 else np.empty(0)
    sims = nearest_neighbours(features, features, exclude_self=True)[0] if n > 1 else np.empty(0)
    removed = int(n - greedy_keep(features, cosine_threshold).sum())
    return DuplicateStats(
        n_images=n,
        file_duplicate_images=sum(len(g) - 1 for g in file_groups),
        hash_duplicate_pairs=count_duplicate_pairs(hashes, hash_threshold),
        hash_duplicate_image_fraction=float((hamming <= hash_threshold).mean()) if n > 1 else 0.0,
        nn_cosine_mean=float(sims.mean()) if n > 1 else float("nan"),
        nn_cosine_median=float(np.median(sims)) if n > 1 else float("nan"),
        cosine_duplicate_image_fraction=float((sims > cosine_threshold).mean()) if n > 1 else 0.0,
        filter_removed=removed,
        filter_removed_fraction=removed / n if n else 0.0,
        mean_pairwise_cosine=mean_pairwise_similarity(features),
    )


def _analyze_split(s: SplitData, class_names: list[str], hash_threshold: int, cosine_threshold: float) -> SplitStats:
    labels = np.array(s.labels)
    stats = _duplicate_stats(s.paths, s.file_hashes, s.hashes, s.features, hash_threshold, cosine_threshold)

    # duplicates whose copy is labeled differently point to label noise
    file_groups = file_duplicate_groups(s.paths, s.file_hashes)
    sims, idxs = nearest_neighbours(s.features, s.features, exclude_self=True)
    cross_label = (sims > cosine_threshold) & (labels != labels[idxs])

    # most similar distinct pairs, each unordered pair listed once
    examples, seen = [], set()
    for i in np.argsort(sims)[::-1]:
        pair = frozenset((int(i), int(idxs[i])))
        if pair in seen:
            continue
        seen.add(pair)
        examples.append(ImagePair(a=str(s.paths[idxs[i]]), b=str(s.paths[i]), cosine=float(sims[i])))
        if len(examples) == NUM_EXAMPLES:
            break

    # what dedupe(CosineDuplicates(), per_class=True) does
    classes = {}
    for c in class_names:
        mask = labels == c
        idx = np.flatnonzero(mask)
        classes[c] = _duplicate_stats([s.paths[i] for i in idx], [s.file_hashes[i] for i in idx],
                                      s.hashes[mask], s.features[mask], hash_threshold, cosine_threshold)

    return SplitStats(
        **asdict(stats),
        class_counts={c: int((labels == c).sum()) for c in class_names},
        file_duplicate_groups=file_groups,
        file_duplicate_mixed_label_groups=sum(len({Path(p).parent.name for p in g}) > 1 for g in file_groups),
        cosine_duplicate_other_label=int(cross_label.sum()),
        most_similar_pairs=examples,
        classes=classes,
    )


def _compare_pair(name_a: str, name_b: str, splits: dict[str, SplitData], class_names: list[str],
                  hash_threshold: int, cosine_threshold: float) -> PairComparison:
    a, b = splits[name_a], splits[name_b]
    hamming = min_hamming_distances(a.hashes, b.hashes)
    sims, idxs = nearest_neighbours(a.features, b.features)
    top = np.argsort(sims)[::-1][:NUM_EXAMPLES]
    file_dups = cross_file_duplicates(a.paths, a.file_hashes, b.paths, b.file_hashes)
    return PairComparison(
        a=name_a,
        b=name_b,
        file_duplicate_fraction=len(file_dups) / len(b.paths),
        file_duplicate_count=len(file_dups),
        hash_duplicate_fraction=float((hamming <= hash_threshold).mean()),
        hash_duplicate_count=int((hamming <= hash_threshold).sum()),
        nn_cosine_mean=float(sims.mean()),
        nn_cosine_median=float(np.median(sims)),
        nn_cosine_p95=float(np.percentile(sims, 95)),
        nn_cosine_duplicate_fraction=float((sims >= cosine_threshold).mean()),
        frechet_distance=frechet_distance(a.features, b.features),
        domain_classifier_auc=domain_classifier_auc(a.features, b.features),
        class_js_distance=float(jensenshannon(class_distribution(a.labels, class_names),
                                              class_distribution(b.labels, class_names), base=2)),
        most_similar_pairs=[
            ImagePair(a=str(a.paths[idxs[i]]), b=str(b.paths[i]), cosine=float(sims[i])) for i in top
        ],
        file_duplicates=file_dups,
    )


def compare(datasets: dict[str, SimpleDataset], cosine_threshold: float = COSINE_THRESHOLD,
            hash_threshold: float = HASH_THRESHOLD) -> SimilarityReport:
    """
    Compute the similarity report between and within datasets, usually via SimpleDataset.analyze or
    SplitDataset.analyze
    datasets: name -> dataset, every pair of them is compared; a single dataset (e.g. "raw") is only analyzed
    cosine_threshold: embedding similarity above which two images count as near-duplicates
    hash_threshold: max share of differing dHash bits for two images to count as near-duplicates
    """
    names = list(datasets)
    first = datasets[names[0]]
    # one grid size for the whole dataset so all hashes have the same length
    hash_size = hash_size_for(first.paths[0])
    hash_bits = hash_size * (hash_size - 1)
    hash_threshold_bits = int(hash_bits * hash_threshold)
    splits = {}
    for name, ds in datasets.items():
        print(f"{name}: hashing and embedding {len(ds)} images")
        splits[name] = SplitData.of(ds, hash_size)

    class_names = sorted({c for ds in datasets.values() for c in ds.class_names})
    report = SimilarityReport(
        timestamp=datetime.now().isoformat(timespec="seconds"),
        dataset=str(first.root),
        settings=ReportSettings(embedding_model=EMBEDDING_MODEL, embedding_image_size=EMBEDDING_IMAGE_SIZE,
                                hash_size=hash_size, hash_bits=hash_bits, hash_threshold_bits=hash_threshold_bits,
                                cosine_threshold=cosine_threshold),
        class_names=class_names,
        file_duplicate_groups=file_duplicate_groups([p for s in splits.values() for p in s.paths],
                                                    [h for s in splits.values() for h in s.file_hashes]),
    )
    for name, s in splits.items():
        print(f"analyzing {name}")
        report.splits[name] = _analyze_split(s, class_names, hash_threshold_bits, cosine_threshold)
    for name_a, name_b in combinations(names, 2):
        print(f"comparing {name_a} <-> {name_b}")
        report.pairs.append(_compare_pair(name_a, name_b, splits, class_names, hash_threshold_bits, cosine_threshold))
    return report
