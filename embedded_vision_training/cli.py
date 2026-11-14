import argparse
from enum import Enum

import dataset_helper
import model_helper
from constants import DATASETS_DIR, MODELS_DIR, EVALUATIONS_DIR, TRAIN_VAL_TEST_SPLIT, SPLIT_SEED
from dataset_helper import download, load, commons, similarity
from model_helper import trainModel, evaluate, commons
from model_helper.modelPipeline import test_model_iteration
from dataset_helper import splitter


class Mode(Enum):
    DOWNLOAD = "download"
    SPLIT = "split"
    TRAIN = "train"
    EVALUATE = "eval"
    FULL = "full"
    SIMILARITY = "similarity"

    def __str__(self) -> str:
        return self.value

def _check_args(**kwargs):
    for k,v in kwargs.items():
        if v is None:
            raise Exception(f"Argument is missing for argument {k}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--mode", type=Mode, choices=list(Mode), help="Set the operation mode")
    parser.add_argument("--slug", type=str, help="The data slug from kaggle to use")
    parser.add_argument("--image-size", type=int)
    parser.add_argument("--channels", type=int)
    parser.add_argument("--epochs", type=int)
    parser.add_argument("--batch-size", type=int)
    parser.add_argument("--learning-rate", type=float, default=1e-3)
    parser.add_argument("--splits", nargs="+", default=["train", "val", "test"],
                        help="Dataset directories to run the similarity check on, e.g. --splits raw")
    parser.add_argument("--export-duplicates", action="store_true")

    args = parser.parse_args()

    _check_args(slug=args.slug)

    model_id = dataset_helper.commons.slug_to_id(args.slug)
    ds_root_dir = DATASETS_DIR / model_id

    match args.mode:
        case Mode.DOWNLOAD:
            download.download_ds_slug(args.slug, None, None)
        case Mode.SPLIT:
            train_ratio, val_ratio, test_ratio = TRAIN_VAL_TEST_SPLIT
            seed = SPLIT_SEED

            train_dir, val_dir, test_dir = splitter.download_and_split_dataset(args.slug, None, train_ratio, val_ratio,
                                                                               seed)
        case Mode.TRAIN:
            _check_args(image_size=args.image_size, batch_size=args.batch_size, channels=args.channels, learning_rate=args.learning_rate, epochs=args.epochs)
            train_ds, val_ds, class_names = load.load_training_datasets(
                ds_root_dir, model_helper.commons.AUGMENTATION, args.image_size,
                args.batch_size)
            model, history, metadata = trainModel.train_new_model(model_id, args.channels, args.image_size, train_ds, val_ds, class_names,
                                       args.learning_rate, args.epochs, None)
        case Mode.EVALUATE:
            _check_args(image_size=args.image_size)
            model_names = model_helper.commons.model_filenames(model_id, None)
            evaluation = evaluate.evaluate_tflite_model(model_names["tflite"],
                                                        dataset_helper.commons.splitted_dataset_dirs(args.slug)["train"],
                                                        args.image_size)
            evaluate.save_results(EVALUATIONS_DIR, evaluation)
        case Mode.FULL:
            _check_args(image_size=args.image_size, channels=args.channels, batch_size=args.batch_size, learning_rate=args.learning_rate, epochs=args.epochs)
            test_model_iteration(args.slug, args.image_size, args.channels, args.batch_size, args.learning_rate,
                                 args.epochs, model_helper.commons.AUGMENTATION, None)
        case Mode.SIMILARITY:
            raw_dir = dataset_helper.download.download_ds_slug(args.slug, None, None)
            report = similarity.compare_splits(ds_root_dir, tuple(args.splits))
            similarity.print_report(report)
            report_path = similarity.save_report(EVALUATIONS_DIR, model_id, report)
            print(f"Report written to {report_path}")
            dup_dir = None
            if args.export_duplicates:
                dup_dir = similarity.export_file_duplicates(report, ds_root_dir / "duplicates")
                print(f"{len(report.file_duplicate_groups)} groups of identical files copied to {dup_dir}")
            similarity.update_metadata(args.slug, report, report_path, dup_dir)

    pass


if __name__ == "__main__":
    main()
