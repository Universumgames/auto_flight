"""model_artifact has to run with a plain python3 (the vision_controller's CMake build and CI have no venv).

Stdlib only, run with `make test` or `python3 -m unittest discover -s tests -t .`
"""
from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
import unittest
import warnings
from dataclasses import replace
from pathlib import Path

from config import ExperimentConfig
from model_artifact import ModelArtifact, ModelMetadata
from model_artifact.export import CExporter, OpResolverCatalog
from model_artifact.export.cpp_metadata import DEFAULT_PACKET_SCHEMA, PACKET, CppMetadata

ROOT = Path(__file__).resolve().parent.parent
# Same model the vision_controller embeds by default (CNN_MODEL_NAME in vision_controller/components/cnn/CMakeLists.txt)
METADATA = ROOT / "models" / "warcoder_flamevision-dataset-for-wildfire-classification.json"
REPO = ROOT.parent
FORBIDDEN = ("numpy", "tensorflow", "keras", "sklearn", "scipy", "ai_edge_litert", "kagglehub", "PIL")


def write_stub_tflm(tflm_dir: Path, codes: list[int]) -> None:
    """
    Minimal esp-tflite-micro headers with an Add<code> method per operator code, valid C++ to compile against
    """
    schema = tflm_dir / "tensorflow/lite/schema/schema_generated.h"
    resolver = tflm_dir / "tensorflow/lite/micro/micro_mutable_op_resolver.h"
    schema.parent.mkdir(parents=True)
    resolver.parent.mkdir(parents=True)
    schema.write_text("#pragma once\nenum BuiltinOperator {\n"
                      + "".join(f"  BuiltinOperator_OP{c} = {c},\n" for c in codes) + "};\n")
    resolver.write_text(
        '#pragma once\n#include "tensorflow/lite/schema/schema_generated.h"\n'
        "enum TfLiteStatus { kTfLiteOk, kTfLiteError };\n"
        "namespace tflite {\ntemplate <unsigned N> class MicroMutableOpResolver {\n public:\n"
        + "".join(f"  TfLiteStatus AddOp{c}() {{\n    return AddBuiltin(BuiltinOperator_OP{c}, nullptr);\n  }}\n"
                  for c in codes)
        + " private:\n  TfLiteStatus AddBuiltin(BuiltinOperator, void*) { return kTfLiteOk; }\n};\n}\n")


def find_nlohmann_include() -> Path | None:
    """
    nlohmann/json.hpp from one of the firmware projects' managed_components, None if none was downloaded yet
    """
    for header in sorted(REPO.glob("*/managed_components/*nlohmann-json/single_include/nlohmann/json.hpp")):
        return header.parent.parent
    return None


NLOHMANN_INCLUDE = find_nlohmann_include()
GLM_INCLUDE = REPO / "shared_components" / "glm" / "upstream"


def write_stub_flight_com(out_dir: Path) -> None:
    """
    flight_com's generated packet headers plus host stubs of the ESP-IDF headers they include
    """
    result = subprocess.run([sys.executable, str(DEFAULT_PACKET_SCHEMA.parent / "gen_packets.py"),
                             "--schema", str(DEFAULT_PACKET_SCHEMA), "--out-cpp", str(out_dir)],
                            capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    (out_dir / "esp_log.h").write_text("#pragma once\n#define ESP_LOGE(tag, ...) ((void) (tag))\n")
    (out_dir / "DeviceId.hpp").write_text(
        "#pragma once\n#include <cstdint>\nnamespace DeviceId { inline uint32_t get32() { return 1; } }\n")


def full_metadata() -> ModelMetadata:
    """
    Metadata as written by training, with config, split and history
    """
    return ModelMetadata(
        name="test", labels=["fire", "none"], image_size=96, channels=3, files={"tflite": "test.tflite"},
        architecture="dscnn", created="2026-01-01T00:00:00",
        config=replace(ExperimentConfig(), tag='quote " and )json"').to_dict(),
        split={"settings": {"ratios": [0.6, 0.2, 0.2], "seed": 42, "stratify": True, "source": "raw",
                            "source_history": [
                                {"op": "dedupe", "filter": "cosine", "threshold": 0.99, "per_class": False,
                                 "removed": 3},
                                {"op": "relabel", "mapping": {"nofire": "none"}},
                            ],
                            "history": [{"op": "remove_leakage", "filter": "exact", "split": "test", "removed": 1}]},
               "counts": {"train": {"fire": 6, "none": 4}, "test": {"fire": 2, "none": 1}}},
        history={"loss": [0.5, float("nan")], "val_accuracy": [0.75, 0.875]},
    )


class StdlibOnlyTest(unittest.TestCase):
    def test_export_imports_no_third_party_module(self):
        # -I: ignore PYTHONPATH and site-packages of the user, like a bare python3 in CI
        code = ("import sys; sys.path.insert(0, sys.argv[1]); import model_artifact.export.__main__; "
                f"print(','.join(sorted(m for m in {FORBIDDEN!r} if m in sys.modules)))")
        result = subprocess.run([sys.executable, "-I", "-c", code, str(ROOT)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.strip(), "", "model_artifact imports third-party modules")


class ExportTest(unittest.TestCase):
    def test_artifact_naming(self):
        artifact = ModelArtifact.from_path(Path("models/x.history.csv"))
        self.assertEqual(artifact, ModelArtifact("x", Path("models")))
        self.assertEqual(artifact.tflite_path, Path("models/x.tflite"))

    def test_metadata_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            artifact = ModelArtifact("x", Path(tmp))
            metadata = ModelMetadata(name="x", labels=["a", "b"], image_size=96, channels=3) \
                .with_file("tflite", artifact.tflite_path, artifact.directory)
            metadata.save(artifact.metadata_path)
            self.assertEqual(metadata.files, {"tflite": "x.tflite"})  # relative, so models/ can be moved
            self.assertEqual(artifact.metadata(), metadata)
            self.assertEqual(artifact.file("tflite"), artifact.tflite_path)
            with self.assertRaises(FileNotFoundError):
                artifact.file("keras")

    def test_c_export(self):
        model = ModelArtifact.from_path(METADATA).tflite()
        codes = model.operator_codes()
        self.assertTrue(codes)
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            write_stub_tflm(tmp / "tflm", codes)
            out = tmp / "out" / "model_data"
            # same command line as vision_controller/components/cnn/CMakeLists.txt
            result = subprocess.run([sys.executable, "-m", "model_artifact.export", "--model", str(METADATA),
                                     "--tflm-dir", str(tmp / "tflm"), "--out", str(out)],
                                    cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            header = out.with_suffix(".h").read_text()
            source = out.with_suffix(".cc").read_text()

        labels = ModelArtifact.from_path(METADATA).labels()
        self.assertIn(f"static constexpr int kNumLabels = {len(labels)};", header)
        self.assertIn(f"static constexpr int kNumModelOps = {len(codes)};", header)
        self.assertIn(f"const unsigned int g_model_len = {len(model)};", source)
        for code in codes:
            self.assertIn(f"resolver.AddOp{code}()", source)

    def test_packet_schema_covers_metadata(self):
        # a new field in config.py / metadata.py needs a property in CNNClassifierMetadata of packets.jtd.json too
        with warnings.catch_warnings():
            warnings.simplefilter("error")
            CppMetadata(full_metadata()).source()
            CppMetadata(ModelArtifact.from_path(METADATA).metadata()).source()

    def test_cpp_metadata_warns_about_unknown_keys(self):
        metadata = full_metadata()
        metadata.split["settings"]["source_history"].append({"op": "merge", "other": "x", "other_history": []})
        with self.assertWarnsRegex(UserWarning, "other_history"):
            source = CppMetadata(metadata).source()
        self.assertIn('.other = "x"', source)  # the known keys are still exported
        self.assertNotIn("other_history", source)

    def test_cpp_metadata_without_config(self):
        # models trained before config / split / history were stored
        metadata = ModelMetadata(name="old", labels=["a", "b"], image_size=96, channels=3)
        source = CppMetadata(metadata).source()
        self.assertIn("m.config = std::nullopt;", source)
        self.assertIn("m.split = std::nullopt;", source)
        self.assertIn("m.history = std::map<std::string, std::vector<float>>{};", source)

    @unittest.skipUnless(shutil.which("c++") and NLOHMANN_INCLUDE, "no C++ compiler or nlohmann/json.hpp")
    def test_generated_cpp_compiles(self):
        model = ModelArtifact.from_path(METADATA).tflite()
        codes = model.operator_codes()
        use = ('#include "model_data.h"\n'
               "#include <cmath>\n"
               "int main() {\n"
               "    const auto& m = model::kMetadata;\n"
               "    bool ok = m.labels.size() == kNumLabels && m.image_size == 96 && m.config && m.config->tag\n"
               "        && m.split && m.split->counts.size() == 2 && m.split->counts.at(\"train\").at(\"fire\") == 6\n"
               "        && m.history.at(\"val_accuracy\").at(1) == 0.875f && std::isnan(m.history.at(\"loss\").at(1))\n"
               "        && m.files.at(\"tflite\") == \"test.tflite\" && !m.files.contains(\"keras\")\n"
               "        && !m.config->paths.root.empty() && m.config->quant.seed == std::nullopt\n"
               "        && m.split->settings.source_history.size() == 2\n"
               "        && m.split->settings.source_history[0].threshold == 0.99f\n"
               "        && m.split->settings.source_history[1].mapping->at(\"nofire\") == \"none\"\n"
               "        && m.split->settings.history[0].split == \"test\" && m.split->settings.history[0].removed == 1u\n"
               "        && g_model_len > 0;\n"
               "    // survives the CBOR round trip the camera link uses\n"
               "    auto cbor = m.serialize();\n"
               "    CNNClassifierMetadata back(cbor.first.get(), cbor.second);\n"
               "    ok = ok && back.split->settings.source_history[1].mapping == m.split->settings.source_history[1].mapping\n"
               "        && back.config->tag == m.config->tag && back.files == m.files;\n"
               "    return ok ? 0 : 1;\n"
               "}\n")
        fixture = full_metadata()
        for metadata in (fixture, ModelArtifact.from_path(METADATA).metadata()):
            with self.subTest(model=metadata.name), tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                write_stub_tflm(tmp / "tflm", codes)
                write_stub_flight_com(tmp / "flight_com")
                catalog = OpResolverCatalog.from_tflm_dir(tmp / "tflm")
                CExporter(model, metadata.labels, catalog, metadata).write(tmp / "model_data")
                (tmp / "use.cc").write_text(use)
                includes = [tmp / "tflm", tmp, tmp / "flight_com", NLOHMANN_INCLUDE, GLM_INCLUDE]
                build = subprocess.run(["c++", "-std=c++20", "-Wall", "-Wextra", "-Werror"]
                                       + [f"-I{path}" for path in includes]
                                       + [str(tmp / "model_data.cc"), str(tmp / "use.cc"), "-o", str(tmp / "use")],
                                       capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stderr)
                if metadata is fixture:  # use.cc checks the fixture's values, the real model only has to compile
                    self.assertEqual(subprocess.run([str(tmp / "use")]).returncode, 0)

    def test_unsupported_op(self):
        model = ModelArtifact.from_path(METADATA).tflite()
        with self.assertRaises(ValueError):
            CExporter(model, ["a"], OpResolverCatalog({}))


if __name__ == "__main__":
    unittest.main()
