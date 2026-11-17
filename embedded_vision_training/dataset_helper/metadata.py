import json
from pathlib import Path
from typing import Any


class DatasetMetadata:
    """
    The metadata.json of a dataset directory: source info, similarity summary, split settings, ...
    """

    def __init__(self, path: Path):
        self.path = path

    def read(self) -> dict[str, Any]:
        if not self.path.is_file():
            return {}
        return json.loads(self.path.read_text(encoding="utf-8"))

    def update(self, data: dict[str, Any]) -> Path:
        """
        Merge data into the existing top-level keys and write the file
        """
        metadata = self.read()
        metadata.update(data)
        self.path.parent.mkdir(parents=True, exist_ok=True)
        self.path.write_text(json.dumps(metadata, indent=2, ensure_ascii=False), encoding="utf-8")
        return self.path
