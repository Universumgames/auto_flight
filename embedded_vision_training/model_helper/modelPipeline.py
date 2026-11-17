from tensorflow.keras import Sequential

import model_helper
from constants import EVALUATIONS_DIR
from dataset_helper import SplitDataset
from model_helper import trainModel, modelConverter, evaluate
from model_helper.historyExporter import save_history


def test_model_iteration(splits: SplitDataset, image_size: int, channel_count: int, batch_size: int,
                         learning_rate: float, epochs: int, augmentation: Sequential | None):
    train_ds = splits.train.to_tf(image_size, batch_size, augmentation, shuffle=True)
    val_ds = splits.val.to_tf(image_size, batch_size)  # never augment validation data

    model_name = splits.root.name

    model, history, metadata = trainModel.train_new_model(model_name, channel_count, image_size, train_ds, val_ds,
                                                          list(splits.class_names), learning_rate, epochs, None)

    metadata.batch_size = batch_size
    metadata.save_metadata()

    save_history(history, model_name)

    filenames = model_helper.commons.model_filenames(model_name)
    tflite_filename = filenames["tflite"]
    modelConverter.export_quantized(model, splits.train, image_size, tflite_filename)

    keras_filename = filenames["model"]

    metrics = evaluate.evaluate_models([keras_filename, tflite_filename], splits.test, image_size)

    evaluate.save_results(EVALUATIONS_DIR, metrics)
