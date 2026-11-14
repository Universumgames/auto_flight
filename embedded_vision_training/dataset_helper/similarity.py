"""Measure how similar dataset splits are to each other and how diverse each split is.

Works on any set of split directories structured as <split>/<class>/<image>, e.g. train/val/test or only raw.
For every split images are described in three ways:
  * a SHA-256 hash of the file bytes for exact file duplicates
  * a difference hash (dHash) on a grid of HASH_SCALE x the image side for exact / near-exact duplicates
  * an embedding from an ImageNet-pretrained MobileNetV2 for semantic similarity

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
  * images filter_duplicates would remove, near-duplicates with a different label, most similar pairs
"""

import csv
import hashlib
import json
import shutil
from dataclasses import asdict, dataclass, field
from datetime import datetime
from itertools import combinations
from pathlib import Path

import numpy as np
import tensorflow as tf
from PIL import Image
from scipy import linalg
from scipy.spatial.distance import jensenshannon
from sklearn.linear_model import LogisticRegression
from sklearn.model_selection import cross_val_score

from dataset_helper import download
from dataset_helper.load import list_split_images

EMBEDDING_IMAGE_SIZE = 224
EMBEDDING_BATCH_SIZE = 64
HASH_SCALE = 0.1  # hash grid side relative to the image side, e.g. 512x512 -> 51x51
HASH_THRESHOLD = 0.08  # max share of differing hash bits to count as near-duplicate
COSINE_THRESHOLD = 0.99  # nearest-neighbour similarity to count as near-duplicate
NUM_EXAMPLES = 10  # most similar cross-split pairs listed in the report
CHUNK_SIZE = 1024
HASH_CHUNK_SIZE = 64  # hash distances need n_chunk x n_images x n_words memory
SEED = 0


# ---------------------------------------------------------------- data

@dataclass
class SplitData:
    """
    Images of one split and their features
    """
    paths: list[Path]
    labels: list[str]
    file_hashes: list[str] = field(default_factory=list)  # SHA-256 per image
    hashes: np.ndarray | None = None  # dHash packed into uint64 words, shape (n_images, n_words)
    features: np.ndarray | None = None  # L2-normalized embeddings, shape (n_images, n_features)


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


# ---------------------------------------------------------------- features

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


def _hamming(chunk: np.ndarray, hashes: np.ndarray) -> np.ndarray:
    """
    Hamming distances between every hash of chunk and every hash of hashes, shape (len(chunk), len(hashes))
    """
    return np.bitwise_count(chunk[:, None, :] ^ hashes[None, :, :]).sum(axis=2, dtype=np.int64)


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


# ---------------------------------------------------------------- metrics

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
                     hash_threshold: int) -> DuplicateStats:
    """
    Exact, hash and cosine duplicate statistics within one set of images
    """
    n = len(paths)
    file_groups = file_duplicate_groups(paths, file_hashes_)
    hamming = min_hamming_distances(hashes, hashes, exclude_self=True) if n > 1 else np.empty(0)
    sims = nearest_neighbours(features, features, exclude_self=True)[0] if n > 1 else np.empty(0)
    removed = int(n - greedy_keep(features, COSINE_THRESHOLD).sum())
    return DuplicateStats(
        n_images=n,
        file_duplicate_images=sum(len(g) - 1 for g in file_groups),
        hash_duplicate_pairs=count_duplicate_pairs(hashes, hash_threshold),
        hash_duplicate_image_fraction=float((hamming <= hash_threshold).mean()) if n > 1 else 0.0,
        nn_cosine_mean=float(sims.mean()) if n > 1 else float("nan"),
        nn_cosine_median=float(np.median(sims)) if n > 1 else float("nan"),
        cosine_duplicate_image_fraction=float((sims > COSINE_THRESHOLD).mean()) if n > 1 else 0.0,
        filter_removed=removed,
        filter_removed_fraction=removed / n if n else 0.0,
        mean_pairwise_cosine=mean_pairwise_similarity(features),
    )


def _analyze_split(s: SplitData, class_names: list[str], hash_threshold: int) -> SplitStats:
    labels = np.array(s.labels)
    stats = _duplicate_stats(s.paths, s.file_hashes, s.hashes, s.features, hash_threshold)

    # duplicates whose copy is labeled differently point to label noise
    file_groups = file_duplicate_groups(s.paths, s.file_hashes)
    sims, idxs = nearest_neighbours(s.features, s.features, exclude_self=True)
    cross_label = (sims > COSINE_THRESHOLD) & (labels != labels[idxs])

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

    # what filter_duplicates does when the splitter calls it per class
    classes = {}
    for c in class_names:
        mask = labels == c
        idx = np.flatnonzero(mask)
        classes[c] = _duplicate_stats([s.paths[i] for i in idx], [s.file_hashes[i] for i in idx],
                                      s.hashes[mask], s.features[mask], hash_threshold)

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
                  hash_threshold: int) -> PairComparison:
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
        nn_cosine_duplicate_fraction=float((sims >= COSINE_THRESHOLD).mean()),
        frechet_distance=frechet_distance(a.features, b.features),
        domain_classifier_auc=domain_classifier_auc(a.features, b.features),
        class_js_distance=float(jensenshannon(class_distribution(a.labels, class_names),
                                              class_distribution(b.labels, class_names), base=2)),
        most_similar_pairs=[
            ImagePair(a=str(a.paths[idxs[i]]), b=str(b.paths[i]), cosine=float(sims[i])) for i in top
        ],
        file_duplicates=file_dups,
    )


def compare_splits(ds_root: Path, split_names: tuple[str, ...] = ("train", "val", "test")) -> SimilarityReport:
    """
    Compute the similarity report between and within the splits of a dataset
    ds_root: dataset dir containing one directory per split, each structured as <split>/<class>/<image>
    split_names: splits to analyze, every pair of them is compared; a single split (e.g. "raw") is only analyzed
    """
    model = _feature_extractor()
    splits = {name: SplitData(*list_split_images(ds_root / name)) for name in split_names}
    # one grid size for the whole dataset so all hashes have the same length
    hash_size = hash_size_for(splits[split_names[0]].paths[0])
    hash_bits = hash_size * (hash_size - 1)
    hash_threshold = int(hash_bits * HASH_THRESHOLD)
    for name, s in splits.items():
        print(f"{name}: hashing and embedding {len(s.paths)} images")
        s.file_hashes = file_hashes(s.paths)
        s.hashes = difference_hashes(s.paths, hash_size)
        s.features = _embed_images(s.paths, model)

    class_names = sorted({l for s in splits.values() for l in s.labels})
    report = SimilarityReport(
        timestamp=datetime.now().isoformat(timespec="seconds"),
        dataset=str(ds_root),
        settings=ReportSettings(embedding_model="MobileNetV2/imagenet", embedding_image_size=EMBEDDING_IMAGE_SIZE,
                                hash_size=hash_size, hash_bits=hash_bits, hash_threshold_bits=hash_threshold,
                                cosine_threshold=COSINE_THRESHOLD),
        class_names=class_names,
        file_duplicate_groups=file_duplicate_groups([p for s in splits.values() for p in s.paths],
                                                    [h for s in splits.values() for h in s.file_hashes]),
    )
    for name, s in splits.items():
        print(f"analyzing {name}")
        report.splits[name] = _analyze_split(s, class_names, hash_threshold)
    for name_a, name_b in combinations(split_names, 2):
        print(f"comparing {name_a} <-> {name_b}")
        report.pairs.append(_compare_pair(name_a, name_b, splits, class_names, hash_threshold))
    return report


def print_report(report: SimilarityReport):
    st = report.settings
    print(f"\nDataset similarity: {report.dataset}")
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

    for name, s in report.splits.items():
        print(row(name, s))
        for c, cs in s.classes.items():
            print(row(f"  {c}", cs))
    print("\nfile dup: byte-identical copies that could be removed  hash pairs: near-duplicate hash pairs")
    print("hash dup / cos dup: share of images with a near-duplicate  nn cos: mean similarity to the closest other image")
    print("filtered: images filter_duplicates removes (per class rows match the splitter, which filters per class)")
    for name, s in report.splits.items():
        print(f"{name}: {s.file_duplicate_mixed_label_groups} identical-file groups with mixed labels, "
              f"{s.cosine_duplicate_other_label} images whose near-duplicate has another label")

    if not report.pairs:
        return
    print(f"\n{'pair':<14}{'file dup':>9}{'hash dup':>9}{'nn cos':>8}{'cos dup':>9}{'FD':>8}{'dom AUC':>9}{'class JS':>10}")
    for p in report.pairs:
        print(f"{p.a + '->' + p.b:<14}{p.file_duplicate_fraction:>9.1%}{p.hash_duplicate_fraction:>9.1%}{p.nn_cosine_mean:>8.3f}"
              f"{p.nn_cosine_duplicate_fraction:>9.1%}{p.frechet_distance:>8.3f}"
              f"{p.domain_classifier_auc:>9.3f}{p.class_js_distance:>10.3f}")
    print("\nfile dup / hash dup / cos dup (pairs): share of the second split's images with an exact / near-duplicate "
          "in the first split")


def export_file_duplicates(report: SimilarityReport, out_dir: Path) -> Path:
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
        for g, group in enumerate(report.file_duplicate_groups, start=1):
            for n, src in enumerate(group, start=1):
                src = Path(src)
                dst = out_dir / f"dup_{g:04d}_{n}{src.suffix}"
                shutil.copy2(src, dst)
                writer.writerow([g, dst.name, src.relative_to(report.dataset)])
    return out_dir


def save_report(out_dir: Path, name: str, report: SimilarityReport) -> Path:
    out_dir.mkdir(parents=True, exist_ok=True)
    path = out_dir / f"{name}.{'-'.join(report.splits)}.similarity.json"
    path.write_text(json.dumps(asdict(report), indent=2))
    return path

def update_metadata(slug: str, report: SimilarityReport, report_path: Path, duplicates_dir: Path | None = None):
    """
    Store the key numbers of a similarity report under "similarity" in the dataset's metadata.json:
    the scores of the printed tables, the duplicate counts and where the full report and exported duplicates are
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

    download.update_metadata(slug, {"similarity": {
        "timestamp": report.timestamp,
        "report": str(report_path),
        "duplicates_dir": str(duplicates_dir) if duplicates_dir is not None else None,
        "settings": asdict(report.settings),
        "file_duplicate_groups": len(report.file_duplicate_groups),
        "file_duplicate_images": sum(len(g) - 1 for g in report.file_duplicate_groups),
        "splits": {
            name: {
                **split_summary(s),
                "file_duplicate_mixed_label_groups": s.file_duplicate_mixed_label_groups,
                "cosine_duplicate_other_label": s.cosine_duplicate_other_label,
                "classes": {c: split_summary(cs) for c, cs in s.classes.items()},
            } for name, s in report.splits.items()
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
            } for p in report.pairs
        ],
    }})


def filter_duplicates(src_files: list[Path], duplicate_threshold: float = COSINE_THRESHOLD) -> list[Path]:
    """
    Remove near-duplicate images based on the cosine similarity of their embeddings.
    Files are processed in the given order: a file is kept unless its similarity to an already kept file is
    greater than duplicate_threshold, so no two of the returned files are more similar than that.
    src_files: image files to filter
    duplicate_threshold: cosine similarity above which two images count as duplicates
    returns: the kept files in their original order
    """
    if not src_files:
        return []
    keep = greedy_keep(_embed_images(src_files, _feature_extractor()), duplicate_threshold)
    return [f for f, k in zip(src_files, keep) if k]
