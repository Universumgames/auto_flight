"""model_artifact has to run with a plain python3 (the vision_controller's CMake build and CI have no venv).

Stdlib only, run with `make test` or `python3 -m unittest discover -s tests -t .`
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from model_artifact import ModelArtifact, ModelMetadata
from model_artifact.export import CExporter, OpResolverCatalog

ROOT = Path(__file__).resolve().parent.parent
METADATA = ROOT / "models" / "fire_smoke_cnn.json"
FORBIDDEN = ("numpy", "tensorflow", "keras", "sklearn", "scipy", "ai_edge_litert", "kagglehub", "PIL")


def write_stub_tflm(tflm_dir: Path, codes: list[int]) -> None:
    """
    Minimal esp-tflite-micro headers with an Add<code> method per operator code
    """
    schema = tflm_dir / "tensorflow/lite/schema/schema_generated.h"
    resolver = tflm_dir / "tensorflow/lite/micro/micro_mutable_op_resolver.h"
    schema.parent.mkdir(parents=True)
    resolver.parent.mkdir(parents=True)
    schema.write_text("".join(f"  BuiltinOperator_OP{c} = {c},\n" for c in codes))
    resolver.write_text("".join(f"  TfLiteStatus AddOp{c}() {{\n    return AddBuiltin(BuiltinOperator_OP{c}, nullptr);\n  }}\n"
                                for c in codes))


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

    def test_unsupported_op(self):
        model = ModelArtifact.from_path(METADATA).tflite()
        with self.assertRaises(ValueError):
            CExporter(model, ["a"], OpResolverCatalog({}))


if __name__ == "__main__":
    unittest.main()
