from tensorflow import keras
from tensorflow.keras import layers


def default_augmentation() -> keras.Sequential:
    """
    Augmentation applied to training batches, never to validation or test data
    """
    return keras.Sequential(
        [
            layers.RandomFlip("horizontal"),
            layers.RandomRotation(0.08),
            layers.RandomZoom(0.15),
            layers.RandomContrast(0.15),
        ],
        name="augmentation",
    )
