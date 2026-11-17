import argparse
from dataclasses import asdict
from enum import Enum

import model_helper
from constants import MODELS_DIR, EVALUATIONS_DIR, TRAIN_VAL_TEST_SPLIT, SPLIT_SEED, DUPLICATE_COSINE_THRESHOLD
from dataset_helper import CosineDuplicates, ExactDuplicates, KaggleSource, SplitDataset, similarity
from model_helper import trainModel, evaluate, commons
from model_helper.modelPipeline import test_model_iteration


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


def build_splits(source: KaggleSource, cosine_threshold: float) -> SplitDataset:
    """
    Download, deduplicate and split the dataset, then drop held-out images that duplicate training images.
    Deterministic, and cheap after the first run since hashes and embeddings are cached in features.npz.
    The resulting split is written to <dataset>/split.json and summarized in metadata.json.
    """
    duplicates = (ExactDuplicates(), CosineDuplicates(cosine_threshold))
    splits = (source.fetch()
              .dedupe(*duplicates)
              .split(TRAIN_VAL_TEST_SPLIT, SPLIT_SEED)
              .remove_leakage(*duplicates))
    manifest = splits.save()
    source.metadata.update({"split": {"manifest": str(manifest), "settings": asdict(splits.settings),
                                      "counts": splits.class_counts()}})
    print(f"Split written to {manifest}")
    return splits


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--mode", type=Mode, choices=list(Mode), help="Set the operation mode")
    parser.add_argument("--slug", type=str, help="The data slug from kaggle to use")
    parser.add_argument("--image-size", type=int)
    parser.add_argument("--channels", type=int)
    parser.add_argument("--epochs", type=int)
    parser.add_argument("--batch-size", type=int)
    parser.add_argument("--learning-rate", type=float, default=1e-3)
    parser.add_argument("--cosine-threshold", type=float, default=DUPLICATE_COSINE_THRESHOLD,
                        help="Embedding similarity above which two images count as duplicates")
    parser.add_argument("--splits", nargs="+", default=["train", "val", "test"],
                        help="Datasets to run the similarity check on, any of raw, train, val, test, e.g. --splits raw")
    parser.add_argument("--export-duplicates", action="store_true")
    parser.add_argument("--materialize", action="store_true",
                        help="With --mode split: also copy the split into <dataset>/{train,val,test}/<class>/")

    args = parser.parse_args()

    _check_args(slug=args.slug)

    source = KaggleSource(args.slug)

    match args.mode:
        case Mode.DOWNLOAD:
            source.download()
        case Mode.SPLIT:
            splits = build_splits(source, args.cosine_threshold)
            if args.materialize:
                for name, path in splits.materialize().items():
                    print(f"{name} copied to {path}")
        case Mode.TRAIN:
            _check_args(image_size=args.image_size, batch_size=args.batch_size, channels=args.channels, learning_rate=args.learning_rate, epochs=args.epochs)
            splits = build_splits(source, args.cosine_threshold)
            train_ds = splits.train.to_tf(args.image_size, args.batch_size, model_helper.commons.AUGMENTATION,
                                          shuffle=True)
            val_ds = splits.val.to_tf(args.image_size, args.batch_size)
            model, history, metadata = trainModel.train_new_model(source.id, args.channels, args.image_size, train_ds, val_ds,
                                                                  list(splits.class_names), args.learning_rate, args.epochs, None)
        case Mode.EVALUATE:
            _check_args(image_size=args.image_size)
            splits = build_splits(source, args.cosine_threshold)
            model_names = model_helper.commons.model_filenames(source.id, None)
            evaluation = evaluate.evaluate_tflite_model(model_names["tflite"], splits.test, args.image_size)
            evaluate.save_results(EVALUATIONS_DIR, evaluation)
        case Mode.FULL:
            _check_args(image_size=args.image_size, channels=args.channels, batch_size=args.batch_size, learning_rate=args.learning_rate, epochs=args.epochs)
            splits = build_splits(source, args.cosine_threshold)
            test_model_iteration(splits, args.image_size, args.channels, args.batch_size, args.learning_rate,
                                 args.epochs, model_helper.commons.AUGMENTATION)
        case Mode.SIMILARITY:
            raw = source.fetch()
            datasets = {"raw": raw}
            if set(args.splits) - {"raw"}:
                datasets.update(build_splits(source, args.cosine_threshold).items())
            report = similarity.compare({name: datasets[name] for name in args.splits}, args.cosine_threshold)
            report.print_report()
            report_path = report.save(EVALUATIONS_DIR, source.id)
            print(f"Report written to {report_path}")
            dup_dir = None
            if args.export_duplicates:
                dup_dir = report.export_file_duplicates(source.root / "duplicates")
                print(f"{len(report.file_duplicate_groups)} groups of identical files copied to {dup_dir}")
            source.metadata.update({"similarity": report.summary(report_path, dup_dir)})

    pass


if __name__ == "__main__":
    main()
