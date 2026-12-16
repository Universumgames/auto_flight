"""Download, split, train, quantize and evaluate the fire/smoke CNN; defaults are in config.py."""
import argparse
from dataclasses import replace
from enum import Enum

from config import DataConfig, ExperimentConfig, ModelConfig, QuantConfig, TrainConfig


class Mode(Enum):
    DOWNLOAD = "download"
    SPLIT = "split"
    TRAIN = "train"
    EVALUATE = "eval"
    DEVICE = "device"
    FULL = "full"
    SIMILARITY = "similarity"

    def __str__(self) -> str:
        return self.value


def _override(config, **values):
    """
    config with every value that was given on the command line (not None)
    """
    return replace(config, **{k: v for k, v in values.items() if v is not None})


def config_from_args(args: argparse.Namespace) -> ExperimentConfig:
    return ExperimentConfig(
        data=_override(DataConfig(), slug=args.slug, cosine_threshold=args.cosine_threshold),
        model=_override(ModelConfig(), image_size=args.image_size, channels=args.channels,
                        architecture=args.architecture),
        train=_override(TrainConfig(), epochs=args.epochs, batch_size=args.batch_size,
                        learning_rate=args.learning_rate),
        quant=QuantConfig(),
        name=args.name,
        tag=args.tag,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--mode", type=Mode, choices=list(Mode), required=True, help="Set the operation mode")
    parser.add_argument("--slug", type=str, help="The data slug from kaggle to use")
    parser.add_argument("--name", type=str, help="Model name, defaults to the slug with '/' -> '_'")
    parser.add_argument("--architecture", type=str)
    parser.add_argument("--image-size", type=int)
    parser.add_argument("--channels", type=int)
    parser.add_argument("--epochs", type=int)
    parser.add_argument("--batch-size", type=int)
    parser.add_argument("--learning-rate", type=float)
    parser.add_argument("--cosine-threshold", type=float,
                        help="Embedding similarity above which two images count as duplicates")
    parser.add_argument("--tag", help="Free-text note stored with the evaluation results (e.g. 'lr=1e-3, no aug')")
    parser.add_argument("--splits", nargs="+", default=["train", "val", "test"],
                        help="Datasets to run the similarity check on, any of raw, train, val, test, e.g. --splits raw")
    parser.add_argument("--export-duplicates", action="store_true")
    parser.add_argument("--materialize", action="store_true",
                        help="With --mode split: also copy the split into <dataset>/{train,val,test}/<class>/")
    device = parser.add_argument_group("--mode device", "evaluate the model on the vision_controller over serial")
    device.add_argument("--port", help="Serial port of the board, found automatically if there's only one")
    device.add_argument("--baud", type=int, default=115200)
    device.add_argument("--samples", type=int, default=100,
                        help="Number of randomly chosen test images to classify, 0 for the whole test set")
    device.add_argument("--seed", type=int,
                        help="Seed of the random subset, to classify the same images again (printed every run)")
    device.add_argument("--max-side", type=int, default=640,
                        help="Downscale test images to this longer side before sending them")
    device.add_argument("--fresh", action="store_true", help="Don't reuse scores cached by an interrupted run")
    device.add_argument("--line-delay", type=float, default=0.002,
                        help="Seconds to pause after every pasted line, doubled automatically when the board loses "
                             "input")

    args = parser.parse_args()

    # imported after parsing, so --help doesn't wait for tensorflow
    from training.experiment import Experiment

    experiment = Experiment(config_from_args(args))

    match args.mode:
        case Mode.DOWNLOAD:
            experiment.download()
        case Mode.SPLIT:
            splits = experiment.prepare_data()
            if args.materialize:
                for name, path in splits.materialize().items():
                    print(f"{name} copied to {path}")
        case Mode.TRAIN:
            experiment.train(experiment.prepare_data())
        case Mode.EVALUATE:
            experiment.evaluate(experiment.prepare_data())
        case Mode.DEVICE:
            experiment.evaluate_device(experiment.prepare_data(), args.port, args.baud, args.samples or None,
                                       args.seed, args.max_side,
                                       args.fresh, args.line_delay)
        case Mode.FULL:
            experiment.run()
        case Mode.SIMILARITY:
            experiment.analyze_similarity(args.splits, args.export_duplicates)


if __name__ == "__main__":
    main()
