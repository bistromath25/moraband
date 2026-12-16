"""
Dual-perspective (768 -> HIDDEN_SIZE)x2 -> 1 NNUE trainer with SCReLU activation.
Reads 32-byte binary BulletFormat (.data) files directly and exports quantized
int16 weights (QA=255, QB=64).

Usage: python train.py --config config.toml [--resume]
"""

import argparse
import logging
import os
import time
import tomllib
from pathlib import Path

import numpy as np
import torch
import torch.nn as nn
from torch.utils.data import DataLoader, IterableDataset

logging.basicConfig(
    level=logging.INFO,
    format="[%(asctime)s] %(levelname)s: %(message)s",
    datefmt="%H:%M:%S",
)

# 32-byte BulletFormat record layout
BULLET_DTYPE = np.dtype(
    [
        ("occ", "<u8"),
        ("pcs", "u1", (16,)),
        ("score", "<i2"),
        ("result", "u1"),  # 0 = Loss, 1 = Draw, 2 = Win (STM perspective)
        ("ksq", "u1"),
        ("opp_ksq", "u1"),
        ("pad", "u1", (3,)),
    ]
)


def format_time(seconds: float) -> str:
    minutes, sec = divmod(int(seconds), 60)
    hours, minutes = divmod(minutes, 60)
    if hours > 0:
        return f"{hours:02d}:{minutes:02d}:{sec:02d}"
    return f"{minutes:02d}:{sec:02d}"


def resolve_device(device_str: str) -> torch.device:
    device_type = device_str.strip().lower()
    if device_type == "mps":
        if not torch.backends.mps.is_available():
            raise RuntimeError(
                "Configured device 'mps' is not available on this machine."
            )
        return torch.device("mps")
    if device_type == "cpu":
        torch.set_num_threads(os.cpu_count() or 4)
        return torch.device("cpu")
    raise ValueError(
        f"Unsupported device '{device_str}' in config. Expected 'mps' or 'cpu'."
    )


class BulletDataset(IterableDataset):
    """Streams random batches from a memory-mapped BulletFormat (.data) file."""

    BIT_SHIFTS = np.arange(64, dtype=np.uint64)
    SQUARES = np.arange(64, dtype=np.int64)

    def __init__(self, path: str, batch_size: int, batches_per_epoch: int):
        super().__init__()
        self.path = path
        self.batch_size = batch_size
        self.batches_per_epoch = batches_per_epoch

    def __iter__(self):
        worker_info = torch.utils.data.get_worker_info()
        if worker_info is None:
            num_batches = self.batches_per_epoch
        else:
            per_worker, remainder = divmod(
                self.batches_per_epoch, worker_info.num_workers
            )
            num_batches = per_worker + (1 if worker_info.id < remainder else 0)

        records = np.memmap(self.path, dtype=BULLET_DTYPE, mode="r")
        num_records = len(records)
        rng = np.random.default_rng()

        for _ in range(num_batches):
            idx = rng.integers(0, num_records, size=self.batch_size)
            batch = records[idx]
            yield self._decode_batch(batch)

    @classmethod
    def _decode_batch(cls, records: np.ndarray):
        """
        Decodes a batch of 32-byte BulletFormat records into [bsz, 64] STM and NTM
        feature index tensors in parallel using vectorized NumPy bit operations.
        Unoccupied squares are filled with padding_idx = 768.
        """

        # [bsz, 64] boolean mask of occupied squares
        occupied = ((records["occ"][:, None] >> cls.BIT_SHIFTS) & 1).astype(bool)

        # Cumulative piece index (0..31) for each square in ascending square order
        piece_order = np.clip(np.cumsum(occupied, axis=1) - 1, 0, 31)

        # Unpack 16 bytes -> 32 nibbles [bsz, 32] in parallel
        pcs = records["pcs"]
        nibbles = np.empty((len(records), 32), dtype=np.int64)
        nibbles[:, 0::2] = pcs & 0x0F
        nibbles[:, 1::2] = pcs >> 4

        # Gather each square's nibble [bsz, 64]
        sq_nibbles = np.take_along_axis(nibbles, piece_order, axis=1)
        color = (sq_nibbles >> 3) & 1
        ptype = sq_nibbles & 0x07

        # Compute feature indices; unoccupied squares map to padding_idx = 768
        sq = cls.SQUARES[None, :]
        stm_idx = np.where(occupied, color * 384 + ptype * 64 + sq, 768)
        ntm_idx = np.where(occupied, (color ^ 1) * 384 + ptype * 64 + (sq ^ 56), 768)

        cp_stm = records["score"].astype(np.float32)
        wdl_stm = records["result"].astype(np.float32) * 0.5
        return (
            torch.from_numpy(stm_idx),
            torch.from_numpy(ntm_idx),
            torch.from_numpy(cp_stm),
            torch.from_numpy(wdl_stm),
        )


class DualPerspectiveNNUE(nn.Module):
    def __init__(self, hidden_size: int = 256):
        super().__init__()
        self.hidden_size = hidden_size
        # Index 768 is the zero-padded slot for unused piece entries
        self.fc1_weight = nn.EmbeddingBag(769, hidden_size, mode="sum", padding_idx=768)
        self.fc1_bias = nn.Parameter(torch.zeros(hidden_size))
        self.fc2_weight = nn.Parameter(torch.empty(hidden_size * 2))
        self.fc2_bias = nn.Parameter(torch.zeros(1))

        nn.init.kaiming_uniform_(self.fc1_weight.weight[:768], a=0.0)
        nn.init.uniform_(
            self.fc2_weight,
            -1.0 / (hidden_size * 2) ** 0.5,
            1.0 / (hidden_size * 2) ** 0.5,
        )
        with torch.no_grad():
            self.fc1_weight.weight[768].zero_()

    def forward(self, stm_idx: torch.Tensor, ntm_idx: torch.Tensor) -> torch.Tensor:
        stm_acc = self.fc1_weight(stm_idx) + self.fc1_bias
        ntm_acc = self.fc1_weight(ntm_idx) + self.fc1_bias

        # SCReLU: clamp(x, 0, 1)^2
        stm_act = torch.clamp(stm_acc, 0.0, 1.0).square()
        ntm_act = torch.clamp(ntm_acc, 0.0, 1.0).square()

        hidden = torch.cat([stm_act, ntm_act], dim=1)
        return (hidden * self.fc2_weight).sum(dim=1) + self.fc2_bias

    @torch.no_grad()
    def clip_weights(self):
        # Default AdamW parameter clipping range from Bullet
        self.fc1_weight.weight[:768].clamp_(-1.98, 1.98)
        self.fc1_weight.weight[768].zero_()
        self.fc1_bias.clamp_(-1.98, 1.98)
        self.fc2_weight.clamp_(-1.98, 1.98)
        self.fc2_bias.clamp_(-1.98, 1.98)


def export_nnue_bin(model: DualPerspectiveNNUE, path: str, qa: int = 255, qb: int = 64):
    fc1_w = np.round(model.fc1_weight.weight[:768].detach().cpu().numpy() * qa).astype(
        np.int16
    )
    fc1_b = np.round(model.fc1_bias.detach().cpu().numpy() * qa).astype(np.int16)
    fc2_w = np.round(model.fc2_weight.detach().cpu().numpy() * qb).astype(np.int16)
    fc2_b = np.round(model.fc2_bias.detach().cpu().numpy() * (qa * qb)).astype(np.int16)

    with open(path, "wb") as f:
        f.write(fc1_w.tobytes())  # [768][HIDDEN_SIZE] int16
        f.write(fc1_b.tobytes())  # [HIDDEN_SIZE] int16
        f.write(fc2_w.tobytes())  # [HIDDEN_SIZE * 2] int16
        f.write(fc2_b.tobytes())  # [1] int16
    logging.info(
        f"Exported quantized network to {path} ({os.path.getsize(path)} bytes)"
    )


def train(cfg: dict, resume: bool = False):
    m_cfg = cfg["model"]
    t_cfg = cfg["training"]
    d_cfg = cfg["data"]

    device = resolve_device(t_cfg["device"])
    logging.info(f"Training on device: {device}")

    out_dir = Path(t_cfg["output_dir"])
    out_dir.mkdir(parents=True, exist_ok=True)

    model = DualPerspectiveNNUE(hidden_size=m_cfg["hidden_size"]).to(device)
    optimizer = torch.optim.AdamW(
        model.parameters(),
        lr=t_cfg["lr"],
        weight_decay=t_cfg["weight_decay"],
    )
    scheduler = torch.optim.lr_scheduler.StepLR(
        optimizer,
        step_size=t_cfg["lr_step_epochs"],
        gamma=t_cfg["lr_gamma"],
    )

    start_epoch = 1
    ckpt_path = out_dir / "latest.pt"
    if resume and ckpt_path.exists():
        ckpt = torch.load(ckpt_path, map_location=device)
        model.load_state_dict(ckpt["model"])
        optimizer.load_state_dict(ckpt["optimizer"])
        scheduler.load_state_dict(ckpt["scheduler"])
        start_epoch = ckpt["epoch"] + 1
        logging.info(f"Resumed from epoch {start_epoch}")

    dataset = BulletDataset(
        path=d_cfg["train_path"],
        batch_size=t_cfg["batch_size"],
        batches_per_epoch=t_cfg["batches_per_epoch"],
    )
    # batch_size=None because BulletDataset yields pre-batched tensors
    loader = DataLoader(
        dataset,
        batch_size=None,
        num_workers=d_cfg["num_workers"],
        persistent_workers=d_cfg["num_workers"] > 0,
    )

    scale = float(m_cfg["scale"])
    wdl_blend = float(d_cfg["wdl_blend"])
    total_batches = t_cfg["batches_per_epoch"]
    batch_size = t_cfg["batch_size"]
    print_every = max(1, total_batches // 20)

    for epoch in range(start_epoch, t_cfg["epochs"] + 1):
        logging.info(f"=== Epoch {epoch}/{t_cfg['epochs']} ===")
        model.train()
        running_loss = 0.0
        t0 = time.time()

        for step, (stm_idx, ntm_idx, cp_stm, wdl_stm) in enumerate(loader, 1):
            stm_idx = stm_idx.to(device, non_blocking=True)
            ntm_idx = ntm_idx.to(device, non_blocking=True)
            cp_stm = cp_stm.to(device, non_blocking=True)
            wdl_stm = wdl_stm.to(device, non_blocking=True)

            optimizer.zero_grad(set_to_none=True)
            out = model(stm_idx, ntm_idx)

            if wdl_blend == 0.0:
                target = torch.sigmoid(cp_stm / scale).unsqueeze(-1)
            else:
                target = (
                    wdl_blend * wdl_stm
                    + (1.0 - wdl_blend) * torch.sigmoid(cp_stm / scale)
                ).unsqueeze(-1)

            loss = torch.mean((torch.sigmoid(out) - target) ** 2)

            loss.backward()
            optimizer.step()
            model.clip_weights()

            batch_loss = loss.item()
            running_loss += batch_loss

            if step % print_every == 0 or step == total_batches:
                elapsed = time.time() - t0
                batches_left = total_batches - step
                eta_str = format_time((elapsed / step) * batches_left)
                avg_loss = running_loss / step
                pos_per_sec = int((step * batch_size) / max(elapsed, 1e-6))
                logging.info(
                    f"Epoch {epoch:02d} [{step}/{total_batches}] | "
                    f"Batch Loss: {batch_loss:.6f} | Avg Loss: {avg_loss:.6f} | "
                    f"Speed: {pos_per_sec:,} pos/s | ETA: {eta_str}"
                )

        scheduler.step()
        elapsed = time.time() - t0
        avg_loss = running_loss / total_batches
        pos_per_sec = int((batch_size * total_batches) / max(elapsed, 1e-6))
        logging.info(
            f"Epoch {epoch:02d}/{t_cfg['epochs']} Complete | Avg Loss: {avg_loss:.6f} | "
            f"LR: {scheduler.get_last_lr()[0]:.6f} | Speed: {pos_per_sec:,} pos/s"
        )

        torch.save(
            {
                "epoch": epoch,
                "model": model.state_dict(),
                "optimizer": optimizer.state_dict(),
                "scheduler": scheduler.state_dict(),
            },
            ckpt_path,
        )

        if epoch % t_cfg["save_every"] == 0 or epoch == t_cfg["epochs"]:
            bin_path = out_dir / f"nnue-epoch{epoch}.bin"
            export_nnue_bin(model, str(bin_path), qa=m_cfg["qa"], qb=m_cfg["qb"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--config", type=str, default="config.toml")
    parser.add_argument("--resume", action="store_true")
    args = parser.parse_args()

    with open(args.config, "rb") as f:
        config = tomllib.load(f)

    train(config, resume=args.resume)
