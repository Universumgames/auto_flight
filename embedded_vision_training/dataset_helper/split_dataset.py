"""A dataset split into train, val and test, all three referencing images of the same source dataset."""

from __future__ import annotations

import json
from collections.abc import Iterator
from dataclasses import asdict, dataclass, field, replace
from pathlib import Path

import numpy as np

from dataset_helper import similarity
from dataset_helper.dataset import SimpleDataset
from dataset_helper.filters import DuplicateFilter

SPLIT_NAMES = ("train", "val", "test")
MANIFEST_NAME = "split.json"


@dataclass(frozen=True)
class SplitSettings:
    """
    Everything needed to reproduce a split, stored in split.json and the dataset's metadata.json
    source: name of the dataset that was split
    source_history: operations applied to the source before splitting, e.g. dedupe
    history: operations applied to the splits afterwards, e.g. remove_leakage
    """
    ratios: tuple[float, float, float]
    seed: int
    stratify: bool
    source: str
    source_history: tuple[dict, ...] = ()
    history: tuple[dict, ...] = ()


@dataclass(frozen=True)
class SplitDataset:
    source: SimpleDataset
    train: SimpleDataset
    val: SimpleDataset
    test: SimpleDataset
    settings: SplitSettings = field(compare=False)

    # ---------------------------------------------------------------- access

    def __getitem__(self, name: str) -> SimpleDataset:
        if name not in SPLIT_NAMES:
            raise KeyError(name)
        return getattr(self, name)

    def items(self) -> Iterator[tuple[str, SimpleDataset]]:
        return ((name, self[name]) for name in SPLIT_NAMES)

    def __iter__(self) -> Iterator[SimpleDataset]:
        return (self[name] for name in SPLIT_NAMES)

    @property
    def class_names(self) -> tuple[str, ...]:
        return self.source.class_names

    @property
    def root(self) -> Path:
        return self.source.root

    def class_counts(self) -> dict[str, dict[str, int]]:
        return {name: ds.class_counts() for name, ds in self.items()}

    # ---------------------------------------------------------------- chainable operations

    def remove_leakage(self, *filters: DuplicateFilter) -> SplitDataset:
        """
        Remove val images that duplicate a train image and test images that duplicate a train or val image,
        so the held-out splits contain nothing the model has (almost) seen during training
        """
        splits = {"train": self.train, "val": self.val, "test": self.test}
        steps = []
        for f in filters:
            for name, reference in (("val", splits["train"]), ("test", splits["train"] + splits["val"])):
                ds = splits[name]
                leaked = f.duplicate_mask(reference, ds)
                removed = int(leaked.sum())
                print(f"{name}: {f.describe()} removed {removed} of {len(ds)} images duplicating {reference.name}")
                step = {"op": "remove_leakage", **f.describe(), "split": name, "removed": removed}
                splits[name] = ds.subset(~leaked, step=step)
                steps.append(step)
        return replace(self, **splits, settings=replace(self.settings, history=self.settings.history + tuple(steps)))

    def pipe(self, *steps) -> SplitDataset:
        """
        Apply custom steps, each a function split dataset -> split dataset
        """
        ds = self
        for step in steps:
            ds = step(ds)
        return ds

    def analyze(self, cosine_threshold: float = similarity.COSINE_THRESHOLD) -> similarity.SimilarityReport:
        """
        Similarity report within and between train, val and test
        """
        return similarity.compare(dict(self.items()), cosine_threshold)

    # ---------------------------------------------------------------- persistence

    def save(self, path: Path | None = None) -> Path:
        """
        Write the split as manifest of image paths relative to the dataset root (default <root>/split.json)
        """
        path = path or self.root / MANIFEST_NAME
        manifest = {
            "settings": asdict(self.settings),
            "class_names": list(self.class_names),
            "counts": self.class_counts(),
            "splits": {name: [str(p.relative_to(self.root)) for p in ds.paths] for name, ds in self.items()},
        }
        path.write_text(json.dumps(manifest, indent=2))
        return path

    @classmethod
    def load(cls, source: SimpleDataset, path: Path | None = None) -> SplitDataset:
        """
        Restore a split written by save; every image of the manifest must be part of source
        """
        path = path or source.root / MANIFEST_NAME
        manifest = json.loads(path.read_text())
        index = {p: i for i, p in enumerate(source.paths)}
        splits = {}
        for name in SPLIT_NAMES:
            try:
                idx = [index[source.root / p] for p in manifest["splits"][name]]
            except KeyError as e:
                raise SystemExit(f"{path} references {e}, which is not part of {source.name}") from e
            splits[name] = source.subset(np.array(idx, dtype=int), name=name)
        s = manifest["settings"]
        settings = SplitSettings(ratios=tuple(s["ratios"]), seed=s["seed"], stratify=s["stratify"], source=s["source"],
                                 source_history=tuple(s["source_history"]), history=tuple(s["history"]))
        return cls(source=source, settings=settings, **splits)

    def materialize(self, out_dir: Path | None = None, copy: bool = True) -> dict[str, Path]:
        """
        Write every split as <out_dir>/<split>/<class>/<image> (default out_dir: dataset root)
        """
        out_dir = out_dir or self.root
        return {name: ds.materialize(out_dir / name, copy) for name, ds in self.items()}
