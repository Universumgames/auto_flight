import re
from pathlib import Path

IMAGE_SUFFIXES = {".jpg", ".jpeg", ".png", ".bmp"}


def normalize(name: str) -> str:
    return re.sub(r"[^a-z0-9]", "", name.lower())


def is_image(f: Path) -> bool:
    return f.is_file() and f.suffix.lower() in IMAGE_SUFFIXES
