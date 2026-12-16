from typing import Protocol

from tensorflow import keras
from tensorflow.keras import layers


class ModelArchitecture(Protocol):
    name: str

    def build(self, model_name: str, num_classes: int, input_shape: tuple[int, int, int]) -> keras.Model: ...


class DepthwiseSeparableCNN:
    """
    Small MobileNet-style CNN of depthwise separable blocks, takes uint8-range RGB images
    """
    name = "dscnn"

    @staticmethod
    def _depthwise_separable_block(x, filters: int, strides: int):
        x = layers.DepthwiseConv2D(3, strides=strides, padding="same", use_bias=False)(x)
        x = layers.BatchNormalization()(x)
        x = layers.ReLU()(x)
        x = layers.Conv2D(filters, 1, padding="same", use_bias=False)(x)
        x = layers.BatchNormalization()(x)
        x = layers.ReLU()(x)
        return x

    def build(self, model_name: str, num_classes: int, input_shape: tuple[int, int, int]) -> keras.Model:
        inputs = keras.Input(shape=input_shape, name="image")

        # Rescale uint8 [0, 255] -> float32 [-1, 1]. This lives inside the graph
        # so the same preprocessing is baked into the exported TFLite model.
        x = layers.Rescaling(1.0 / 127.5, offset=-1.0)(inputs)

        x = layers.Conv2D(8, 3, strides=2, padding="same", use_bias=False)(x)
        x = layers.BatchNormalization()(x)
        x = layers.ReLU()(x)

        x = self._depthwise_separable_block(x, 16, strides=1)
        x = self._depthwise_separable_block(x, 32, strides=2)
        x = self._depthwise_separable_block(x, 32, strides=1)
        x = self._depthwise_separable_block(x, 64, strides=2)
        x = self._depthwise_separable_block(x, 64, strides=1)

        x = layers.GlobalAveragePooling2D()(x)
        x = layers.Dropout(0.3)(x)
        outputs = layers.Dense(num_classes, activation="softmax", name="class")(x)

        return keras.Model(inputs, outputs, name=model_name)


ARCHITECTURES: dict[str, type[ModelArchitecture]] = {
    DepthwiseSeparableCNN.name: DepthwiseSeparableCNN,
}


def architecture_by_name(name: str) -> ModelArchitecture:
    if name not in ARCHITECTURES:
        raise SystemExit(f"Unknown architecture {name!r}, available: {sorted(ARCHITECTURES)}")
    return ARCHITECTURES[name]()
