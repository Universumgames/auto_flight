from __future__ import annotations

from pathlib import Path

from model_artifact.artifact import ModelArtifact
from model_artifact.export.cpp_metadata import DEFAULT_PACKET_SCHEMA, CppMetadata
from model_artifact.export.tflm import OpResolverCatalog
from model_artifact.metadata import ModelMetadata
from model_artifact.tflite import TFLiteModel


class CExporter:
    """
    Writes a .tflite model and its labels as C array (<out>.h / <out>.cc) for the vision_controller,
    together with a tflite::MicroMutableOpResolver registering exactly the ops the model uses
    metadata: if given, also written as model::kMetadata, a CNNClassifierMetadata packet (see cpp_metadata.py)
    packet_schema: packets.jtd.json defining CNNClassifierMetadata, only used with metadata
    """

    def __init__(self, model: TFLiteModel, labels: list[str], catalog: OpResolverCatalog,
                 metadata: ModelMetadata | None = None, packet_schema: Path = DEFAULT_PACKET_SCHEMA):
        self.model = model
        self.labels = labels
        self.ops = catalog.resolve(model.operator_codes())
        self.metadata = CppMetadata(metadata, packet_schema) if metadata is not None else None

    @classmethod
    def from_artifact(cls, artifact: ModelArtifact, catalog: OpResolverCatalog,
                      packet_schema: Path = DEFAULT_PACKET_SCHEMA) -> CExporter:
        metadata = artifact.metadata()
        return cls(artifact.tflite(), metadata.labels, catalog, metadata, packet_schema)

    def header(self) -> str:
        return (
            "#pragma once\n#include <cstdint>\n"
            '#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"\n\n'
            "extern const unsigned char g_model[];\n"
            "extern const unsigned int g_model_len;\n"
            f"static const char* modelName = \"{self.model.name}\";\n"
            "static const char* kLabels[] = { \n"
            + ",\n".join(f'    "{label}"' for label in self.labels)
            + "\n};\n"
              f'static constexpr int kNumLabels = {len(self.labels)};\n\n'
              f"// ops used by the model: {', '.join(op for op, _ in self.ops)}\n"
              f"static constexpr int kNumModelOps = {len(self.ops)};\n"
              "using ModelOpResolver = tflite::MicroMutableOpResolver<kNumModelOps>;\n"
              "// registers every op of g_model with resolver\n"
              "TfLiteStatus registerModelOps(ModelOpResolver& resolver);\n"
            + (self.metadata.header() if self.metadata else "")
        )

    def source(self, header_name: str) -> str:
        data = self.model.data
        lines = [", ".join(f"0x{b:02x}" for b in data[i:i + 12]) for i in range(0, len(data), 12)]
        return (
            f'#include "{header_name}"\n\n'
            f"// generated from {self.model.name} ({len(data)} bytes)\n"
            "alignas(16) const unsigned char g_model[] = {\n  "
            + ",\n  ".join(lines)
            + "\n};\n"
              f"const unsigned int g_model_len = {len(data)};\n\n"
              "TfLiteStatus registerModelOps(ModelOpResolver& resolver) {\n"
            + "".join(f"    if (TfLiteStatus status = resolver.{method}(); status != kTfLiteOk) return status;\n"
                      for _, method in self.ops)
            + "    return kTfLiteOk;\n}\n"
            + (self.metadata.source() if self.metadata else "")
        )

    def write(self, output_base: Path) -> tuple[Path, Path]:
        """
        output_base: writes <output_base>.h and <output_base>.cc
        """
        output_base.parent.mkdir(parents=True, exist_ok=True)
        header = output_base.with_suffix(".h")
        source = output_base.with_suffix(".cc")
        header.write_text(self.header())
        source.write_text(self.source(header.name))
        print(f"wrote {output_base}.h/.cc ({len(self.model)} bytes, {len(self.ops)} ops)")
        return header, source
