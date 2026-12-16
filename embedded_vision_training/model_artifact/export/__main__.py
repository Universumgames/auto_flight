"""Export a .tflite model and its labels as a C array (<out>.h / <out>.cc) for the vision_controller.

Run from the embedded_vision_training directory with any Python >= 3.9, no venv needed:
    python3 -m model_artifact.export --model models/<name>.json --tflm-dir <esp-tflite-micro> --out <base>
"""
import argparse
from pathlib import Path

from model_artifact.artifact import ModelArtifact
from model_artifact.export.c_exporter import CExporter
from model_artifact.export.cpp_metadata import DEFAULT_PACKET_SCHEMA
from model_artifact.export.tflm import OpResolverCatalog


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--model", type=Path, required=True,
                        help="metadata <name>.json of the model to export, labels and the .tflite file are taken "
                             "from it (any other file of the model, e.g. <name>.tflite, works too)")
    parser.add_argument("--out", type=Path, required=True, help="output base path, writes <out>.h and <out>.cc")
    parser.add_argument("--tflm-dir", type=Path, required=True,
                        help="esp-tflite-micro component dir the firmware is built against")
    parser.add_argument("--packet-schema", type=Path, default=DEFAULT_PACKET_SCHEMA,
                        help="flight_com packets.jtd.json defining CNNClassifierMetadata, the type of model::kMetadata "
                             f"(default: {DEFAULT_PACKET_SCHEMA})")
    args = parser.parse_args()

    artifact = ModelArtifact.from_path(args.model)
    catalog = OpResolverCatalog.from_tflm_dir(args.tflm_dir)
    CExporter.from_artifact(artifact, catalog, args.packet_schema).write(args.out)


if __name__ == "__main__":
    main()
