#!/usr/bin/env python3
"""Train a first Scrabble policy/value model from self-play JSONL."""

from __future__ import annotations

import argparse
import json
import time
from pathlib import Path
from typing import Any


ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZ?"
BOARD_SIZE = 15
ACTION_FEATURES = 92


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Train a variable-candidate Scrabble policy/value network from self-play JSONL."
    )
    parser.add_argument("--data", required=True, help="Path to examples.jsonl from self_play_data.")
    parser.add_argument("--out", default="training_runs/self_play/model.pt", help="Model checkpoint path.")
    parser.add_argument("--resume", default=None, help="Optional checkpoint to resume from.")
    parser.add_argument("--no-resume-optimizer", action="store_true", help="Only resume model weights, not optimizer.")
    parser.add_argument("--epochs", type=int, default=5)
    parser.add_argument("--batch-size", type=int, default=16)
    parser.add_argument("--hidden", type=int, default=256)
    parser.add_argument("--lr", type=float, default=1e-3)
    parser.add_argument("--value-scale", type=float, default=200.0)
    parser.add_argument("--policy-weight", type=float, default=1.0)
    parser.add_argument("--value-weight", type=float, default=1.0)
    parser.add_argument("--max-examples", type=int, default=0, help="Limit loaded examples for smoke runs.")
    parser.add_argument("--device", default="auto", choices=["auto", "cpu", "mps", "cuda"])
    parser.add_argument("--wandb", action="store_true", help="Log training metrics to Weights & Biases.")
    parser.add_argument("--wandb-project", default="scrabble-engine")
    parser.add_argument("--wandb-entity", default=None)
    parser.add_argument("--wandb-run-name", default=None)
    parser.add_argument("--wandb-id", default=None)
    parser.add_argument("--wandb-resume", default=None, choices=["allow", "must", "never", "auto"])
    parser.add_argument("--wandb-mode", default=None, choices=["online", "offline", "disabled"])
    return parser.parse_args()


def import_torch():
    try:
        import torch
        import torch.nn as nn
        import torch.nn.functional as F
    except ImportError as exc:
        raise SystemExit(
            "PyTorch is required for training. Install torch, then rerun this script."
        ) from exc
    return torch, nn, F


def init_wandb(args: argparse.Namespace, device: str, example_count: int, obs_dim: int):
    if not args.wandb:
        return None
    try:
        import wandb
    except ImportError as exc:
        raise SystemExit("wandb is not installed. Install it with `python3 -m pip install wandb`.") from exc

    config = vars(args).copy()
    config.update({
        "device_selected": device,
        "examples": example_count,
        "obs_dim": obs_dim,
        "action_dim": ACTION_FEATURES,
    })
    return wandb.init(
        project=args.wandb_project,
        entity=args.wandb_entity,
        name=args.wandb_run_name,
        id=args.wandb_id,
        resume=args.wandb_resume,
        mode=args.wandb_mode,
        config=config,
    )


def choose_device(torch: Any, requested: str) -> str:
    mps_available = hasattr(torch.backends, "mps") and torch.backends.mps.is_available()
    if requested == "mps" and not mps_available:
        raise SystemExit("MPS was requested, but torch.backends.mps.is_available() is false.")
    if requested == "cuda" and not torch.cuda.is_available():
        raise SystemExit("CUDA was requested, but torch.cuda.is_available() is false.")
    if requested != "auto":
        return requested
    if torch.cuda.is_available():
        return "cuda"
    if mps_available:
        return "mps"
    return "cpu"


def tile_counts(tiles: str) -> list[float]:
    counts = [0.0] * len(ALPHABET)
    for tile in tiles:
        tile = tile.upper()
        if tile in ALPHABET:
            counts[ALPHABET.index(tile)] += 1.0
    return [value / 7.0 for value in counts]


def action_features(candidate: dict[str, Any]) -> list[float]:
    features: list[float] = []
    action_type = candidate.get("type", "pass")
    features.extend([
        1.0 if action_type == "place" else 0.0,
        1.0 if action_type == "exchange" else 0.0,
        1.0 if action_type == "pass" else 0.0,
    ])

    row = int(candidate.get("row", -1))
    col = int(candidate.get("col", -1))
    features.extend(1.0 if row == index else 0.0 for index in range(BOARD_SIZE))
    features.extend(1.0 if col == index else 0.0 for index in range(BOARD_SIZE))

    direction = int(candidate.get("direction", 0))
    features.extend([1.0 if direction == 0 else 0.0, 1.0 if direction == 1 else 0.0])

    word = str(candidate.get("word", ""))
    exchange = str(candidate.get("exchange", ""))
    blank_positions = candidate.get("blank_positions", [])
    score = float(candidate.get("score", 0.0))
    features.append(min(len(word), BOARD_SIZE) / float(BOARD_SIZE))
    features.append(score / 100.0)
    features.extend(tile_counts(word))
    features.extend(tile_counts(exchange))
    features.append(min(len(blank_positions), 7) / 7.0)

    if len(features) != ACTION_FEATURES:
        raise ValueError(f"action feature size mismatch: {len(features)}")
    return features


def load_examples(path: Path, max_examples: int) -> list[dict[str, Any]]:
    examples: list[dict[str, Any]] = []
    with path.open("r", encoding="utf-8") as handle:
        for line in handle:
            if max_examples > 0 and len(examples) >= max_examples:
                break
            raw = json.loads(line)
            candidates = raw.get("candidates", [])
            if not candidates:
                continue
            visits = [max(0.0, float(candidate.get("visits", 0.0))) for candidate in candidates]
            total_visits = sum(visits)
            if total_visits <= 0.0:
                visits = [1.0] * len(candidates)
                total_visits = float(len(candidates))
            examples.append({
                "game": int(raw.get("game", 0)),
                "observation": [float(value) for value in raw["observation"]],
                "actions": [action_features(candidate) for candidate in candidates],
                "policy": [visit / total_visits for visit in visits],
                "value": float(raw["final_spread"]),
            })
    if not examples:
        raise ValueError(f"no trainable examples found in {path}")
    return examples


def dataset_stats(examples: list[dict[str, Any]]) -> dict[str, float]:
    candidate_counts = [len(item["actions"]) for item in examples]
    values = [float(item["value"]) for item in examples]
    return {
        "dataset/examples": float(len(examples)),
        "dataset/games": float(len({int(item["game"]) for item in examples})),
        "dataset/avg_candidates": sum(candidate_counts) / max(1, len(candidate_counts)),
        "dataset/max_candidates": float(max(candidate_counts, default=0)),
        "dataset/avg_final_spread": sum(values) / max(1, len(values)),
        "dataset/max_abs_final_spread": max((abs(value) for value in values), default=0.0),
    }


def batches(examples: list[dict[str, Any]], batch_size: int):
    for start in range(0, len(examples), batch_size):
        yield examples[start:start + batch_size]


def make_model(torch: Any, nn: Any, obs_dim: int, hidden: int):
    class ScrabblePolicyValueNet(nn.Module):
        def __init__(self) -> None:
            super().__init__()
            self.obs = nn.Sequential(
                nn.Linear(obs_dim, hidden),
                nn.ReLU(),
                nn.Linear(hidden, hidden),
                nn.ReLU(),
            )
            self.action = nn.Sequential(
                nn.Linear(ACTION_FEATURES, hidden),
                nn.ReLU(),
            )
            self.policy = nn.Linear(hidden, 1)
            self.value = nn.Linear(hidden, 1)

        def forward_value(self, obs_batch):
            encoded = self.obs(obs_batch)
            return self.value(encoded).squeeze(-1), encoded

        def policy_logits(self, encoded_obs, action_batch):
            action_encoded = self.action(action_batch)
            combined = torch.tanh(encoded_obs.unsqueeze(0) + action_encoded)
            return self.policy(combined).squeeze(-1)

    return ScrabblePolicyValueNet()


def main() -> int:
    args = parse_args()
    torch, nn, F = import_torch()
    device = choose_device(torch, args.device)
    mps_built = hasattr(torch.backends, "mps") and torch.backends.mps.is_built()
    mps_available = hasattr(torch.backends, "mps") and torch.backends.mps.is_available()
    print(
        f"training device={device} "
        f"torch={torch.__version__} "
        f"mps_built={mps_built} "
        f"mps_available={mps_available}"
    )
    data_path = Path(args.data)
    out_path = Path(args.out)
    examples = load_examples(data_path, args.max_examples)
    obs_dim = len(examples[0]["observation"])
    wandb_run = init_wandb(args, device, len(examples), obs_dim)
    model = make_model(torch, nn, obs_dim, args.hidden).to(device)
    optimizer = torch.optim.AdamW(model.parameters(), lr=args.lr)
    start_epoch = 1
    resume_path = Path(args.resume) if args.resume else None
    if resume_path is not None and resume_path.exists():
        checkpoint = torch.load(resume_path, map_location=device)
        if int(checkpoint.get("obs_dim", obs_dim)) != obs_dim:
            raise SystemExit(f"resume checkpoint obs_dim does not match dataset: {resume_path}")
        if int(checkpoint.get("action_dim", ACTION_FEATURES)) != ACTION_FEATURES:
            raise SystemExit(f"resume checkpoint action_dim does not match trainer: {resume_path}")
        if int(checkpoint.get("hidden", args.hidden)) != args.hidden:
            raise SystemExit(f"resume checkpoint hidden size does not match --hidden: {resume_path}")
        model.load_state_dict(checkpoint["model_state"])
        if not args.no_resume_optimizer and "optimizer_state" in checkpoint:
            optimizer.load_state_dict(checkpoint["optimizer_state"])
        start_epoch = int(checkpoint.get("epochs_trained", 0)) + 1
        print(f"resumed checkpoint {resume_path} at epoch {start_epoch}")
    if wandb_run is not None:
        import wandb

        wandb.watch(model, log="gradients", log_freq=100)
        wandb.log(dataset_stats(examples), step=0)

    for local_epoch in range(1, args.epochs + 1):
        epoch = start_epoch + local_epoch - 1
        epoch_started = time.perf_counter()
        total_loss = 0.0
        total_policy = 0.0
        total_value = 0.0
        seen = 0
        for batch in batches(examples, args.batch_size):
            obs = torch.tensor([item["observation"] for item in batch], dtype=torch.float32, device=device)
            values = torch.tensor(
                [
                    max(-1.0, min(1.0, item["value"] / max(args.value_scale, 1.0)))
                    for item in batch
                ],
                dtype=torch.float32,
                device=device,
            )

            optimizer.zero_grad()
            value_pred, encoded = model.forward_value(obs)
            value_loss = F.mse_loss(value_pred, values)
            policy_losses = []
            for index, item in enumerate(batch):
                actions = torch.tensor(item["actions"], dtype=torch.float32, device=device)
                target = torch.tensor(item["policy"], dtype=torch.float32, device=device)
                logits = model.policy_logits(encoded[index], actions)
                policy_losses.append(-(target * F.log_softmax(logits, dim=0)).sum())
            policy_loss = torch.stack(policy_losses).mean()
            loss = args.value_weight * value_loss + args.policy_weight * policy_loss
            loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            optimizer.step()

            batch_count = len(batch)
            seen += batch_count
            total_loss += float(loss.detach().cpu()) * batch_count
            total_policy += float(policy_loss.detach().cpu()) * batch_count
            total_value += float(value_loss.detach().cpu()) * batch_count

        denom = max(1, seen)
        elapsed = time.perf_counter() - epoch_started
        metrics = {
            "epoch": epoch,
            "epoch/local": local_epoch,
            "loss/train": total_loss / denom,
            "loss/policy": total_policy / denom,
            "loss/value": total_value / denom,
            "examples/seen": seen,
            "speed/examples_per_second": seen / max(elapsed, 1e-9),
            "time/epoch_seconds": elapsed,
        }
        print(
            f"epoch {local_epoch}/{args.epochs} global_epoch={epoch} "
            f"loss={metrics['loss/train']:.4f} "
            f"policy={metrics['loss/policy']:.4f} "
            f"value={metrics['loss/value']:.4f} "
            f"examples={seen} "
            f"examples_sec={metrics['speed/examples_per_second']:.1f}"
        )
        if wandb_run is not None:
            wandb_run.log(metrics, step=epoch)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    torch.save(
        {
            "model_state": model.state_dict(),
            "obs_dim": obs_dim,
            "action_dim": ACTION_FEATURES,
            "hidden": args.hidden,
            "value_scale": args.value_scale,
            "source": str(data_path),
            "epochs_trained": start_epoch + args.epochs - 1,
            "optimizer_state": optimizer.state_dict(),
        },
        out_path,
    )
    if wandb_run is not None:
        import wandb

        artifact = wandb.Artifact(out_path.stem, type="model")
        artifact.add_file(str(out_path))
        wandb_run.log_artifact(artifact)
        wandb_run.finish()
    print(f"saved {out_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
