"""Convert the trained Keras model to a fully int8-quantized .tflite model.

Full integer quantization (int8 in, int8 out, int8 weights/activations) is
required for TensorFlow Lite Micro on ESP32: there's no FPU-friendly path
for float32 inference at any useful framerate, and the int8 model is ~4x
smaller than float32.
"""
import tensorflow as tf
from ai_edge_litert.interpreter import Interpreter
from tensorflow import keras

from config import QuantConfig
from dataset_helper import SimpleDataset
from model_artifact import ModelArtifact, TFLiteModel


class Int8Quantizer:
    def __init__(self, config: QuantConfig):
        self.config = config

    # PyCharm can't statically resolve tf.lite.* / tf.int8 (TensorFlow lazy-loads them)
    # noinspection PyUnresolvedReferences
    def quantize(self, model: keras.Model, calibration: SimpleDataset, image_size: int) -> bytes:
        """
        Quantize the model for embedded use
        calibration: images to calibrate the quantization ranges with, usually the training data
        returns: serialized quantized .tflite flatbuffer
        """
        converter = tf.lite.TFLiteConverter.from_keras_model(model)
        converter.optimizations = [tf.lite.Optimize.DEFAULT]
        converter.representative_dataset = lambda: calibration.representative(
            image_size, num_samples=self.config.calibration_samples, seed=self.config.seed)
        converter.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
        converter.inference_input_type = tf.int8  # input tensor is int8
        converter.inference_output_type = tf.int8  # output tensor is int8
        return converter.convert()

    def export(self, model: keras.Model, calibration: SimpleDataset, image_size: int,
               artifact: ModelArtifact) -> TFLiteModel:
        """
        Quantize the model and write it to artifact.tflite_path
        """
        tflite_model = TFLiteModel(self.quantize(model, calibration, image_size), artifact.tflite_path.name)
        artifact.tflite_path.write_bytes(tflite_model.data)

        interpreter = Interpreter(model_content=tflite_model.data)
        input_details = interpreter.get_input_details()[0]
        output_details = interpreter.get_output_details()[0]

        print(f"Wrote {artifact.tflite_path} ({len(tflite_model) / 1024:.1f} KB)")
        print(f"Input:  dtype={input_details['dtype'].__name__}, shape={input_details['shape']}, "
              f"scale={input_details['quantization'][0]:.6f}, zero_point={input_details['quantization'][1]}")
        print(f"Output: dtype={output_details['dtype'].__name__}, shape={output_details['shape']}, "
              f"scale={output_details['quantization'][0]:.6f}, zero_point={output_details['quantization'][1]}")
        return tflite_model
