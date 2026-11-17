"""Where datasets come from: a source knows its dataset directory and fetches the raw images as a SimpleDataset.

Dataset directory layout:
    <root>/raw/<class>/<image>   every image, flattened from the source's own folder structure
    <root>/metadata.json         see DatasetMetadata
    <root>/features.npz          see FeatureStore
    <root>/split.json            see SplitDataset.save
"""

import json
import shutil
import urllib.request
from pathlib import Path
from typing import Any, Protocol

import kagglehub

from constants import DATASETS_DIR
from dataset_helper.commons import is_image, normalize
from dataset_helper.dataset import SimpleDataset
from dataset_helper.metadata import DatasetMetadata


def find_class_dirs(download_path: Path, class_aliases: dict[str, list[str]] | None = None) -> dict[str, list[Path]]:
    """Find every source directory per class among all subdirectories.

    Some datasets (e.g. the default FLAME-derived one) ship their own
    train/valid/test split, each with its own fire/nofire/... subfolders.
    We deliberately flatten all of those together into raw/<class>/:
    SimpleDataset.split does its own train/val/test split downstream, and
    keeping the source split separate would just waste held-out images.

    Folder names are matched against classes after normalizing them:
    1. an explicit alias, e.g. {"none": ["nofire"]} maps "nofire" to "none"
    2. a class name, e.g. {"fire": []} maps "fire" to "fire"
    3. otherwise the folder keeps its own name as class, so None / {} keeps
       the dataset's classes as-is.
    """
    class_aliases = class_aliases or {}

    # normalized folder name -> class name
    class_of = {}
    for cls, aliases in class_aliases.items():
        for alias in aliases:
            class_of.setdefault(normalize(alias), cls)
    for cls in class_aliases:
        # setdefault: an explicit alias of another class takes precedence
        class_of.setdefault(normalize(cls), cls)

    found = {}
    for d in sorted(download_path.rglob("*")):
        if not d.is_dir() or not any(is_image(f) for f in d.iterdir()):
            continue
        # Unknown folders become their own class; storing the first seen name
        # merges e.g. train/Smoke and valid/smoke into one class.
        cls = class_of.setdefault(normalize(d.name), d.name)
        found.setdefault(cls, []).append(d)
    return found


class DatasetSource(Protocol):
    @property
    def id(self) -> str: ...

    @property
    def root(self) -> Path: ...

    def fetch(self) -> SimpleDataset: ...


class LocalSource:
    """
    Images already on disk as <raw_dir>/<class>/<image>
    root: dataset directory for metadata and caches, defaults to the parent of raw_dir
    """

    def __init__(self, raw_dir: Path, root: Path | None = None):
        self.raw_dir = raw_dir
        self._root = root if root is not None else raw_dir.parent

    @property
    def id(self) -> str:
        return self._root.name

    @property
    def root(self) -> Path:
        return self._root

    @property
    def metadata(self) -> DatasetMetadata:
        return DatasetMetadata(self.root / "metadata.json")

    def fetch(self) -> SimpleDataset:
        return SimpleDataset.from_dir(self.raw_dir, name="raw", root=self.root)


class KaggleSource(LocalSource):
    """
    A Kaggle dataset, downloaded via kagglehub into <datasets_dir>/<owner>_<name>/raw/<class>/
    slug: 'owner/dataset-name' with an optional '/versions/<n>' suffix
    class_aliases: aliases dict to merge multiple classes; folders not covered by it keep their own name
    """

    def __init__(self, slug: str, class_aliases: dict[str, list[str]] | None = None,
                 datasets_dir: Path = DATASETS_DIR):
        self.slug = slug
        self.class_aliases = class_aliases
        root = datasets_dir / slug.replace("/", "_")
        super().__init__(root / "raw", root)

    @property
    def id(self) -> str:
        return self.slug.replace("/", "_")

    def fetch(self) -> SimpleDataset:
        self.download()
        return super().fetch()

    def download(self) -> Path:
        """
        Download the dataset and copy every image into raw/<class>/, skipped if raw/ already exists
        returns: the raw directory
        """
        if self.raw_dir.is_dir():
            print(f"Existing dataset directory '{self.raw_dir}', not redownloading")
            return self.raw_dir

        print(f"Downloading '{self.slug}' via kagglehub ...")
        download_path = Path(kagglehub.dataset_download(self.slug))
        print(f"Downloaded to {download_path}")

        class_dirs = find_class_dirs(download_path, self.class_aliases)
        if not class_dirs:
            raise SystemExit(
                f"Could not find any folders containing images under {download_path}.\n"
                f"Inspect that path yourself and copy images into {self.raw_dir}/<class>/ by hand."
            )

        self.raw_dir.mkdir(parents=True, exist_ok=True)
        for cls, src_dirs in class_dirs.items():
            dst_dir = self.raw_dir / cls
            dst_dir.mkdir(parents=True, exist_ok=True)
            n = 0
            for src_dir in src_dirs:
                # Prefix with the parent folder name (e.g. "train", "valid") so
                # files with the same name in different source splits don't
                # overwrite each other.
                prefix = src_dir.parent.name
                for f in src_dir.iterdir():
                    if is_image(f):
                        shutil.copy2(f, dst_dir / f"{prefix}_{f.name}")
                        n += 1
                print(f"  {src_dir} -> {dst_dir}/{prefix}_*")
            print(f"  {cls}: {n} files total")

        missing = set(self.class_aliases or {}) - set(class_dirs)
        if missing:
            print(f"\nNo folder found for: {sorted(missing)} -- add {self.raw_dir}/{{{'/'.join(sorted(missing))}}} yourself.")

        path = self.metadata.update(self._kaggle_info(download_path))
        print(f"Saved metadata to {path}")
        return self.raw_dir

    def _kaggle_info(self, download_path: Path) -> dict[str, Any]:
        """
        download_path: path returned by kagglehub, ending in 'versions/<n>'; records the version actually downloaded
        """
        ref = "/".join(self.slug.split("/")[:2])
        with urllib.request.urlopen(f"https://www.kaggle.com/api/v1/datasets/view/{ref}", timeout=30) as response:
            info = json.load(response)
        return {
            "slug": ref,
            "url": f"https://www.kaggle.com/datasets/{ref}",
            "title": info.get("title"),
            "subtitle": info.get("subtitle"),
            "license": info.get("licenseName"),
            "owner": info.get("ownerRef"),
            "version": int(download_path.name) if download_path.name.isdigit() else None,
            "latest_version": info.get("currentVersionNumber"),
            "last_updated": info.get("lastUpdated"),
            "description": info.get("description"),
        }
