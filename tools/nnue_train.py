"""Trains the evaluation network on positions scored by Stockfish.

    python tools/nnue_train.py <folder with part*.bin> <output.nnue> [--hidden 512] [--steps 60000] [--batch 16384] [--limit positions]

The network, for one position:

    768 inputs, twice: "is there a <one of 12 pieces> on <one of 64 squares>?",
        once as the side to move sees the board and once as the opponent does.
        Each view is mirrored left to right if its king is on files e to h, so
        the network learns every pattern only once.
      |   one table of weights, the same for both views
    2 x HIDDEN numbers (the "accumulators"), each squeezed to 0..1 and squared
      |   one of 8 sets of weights, by how many pieces are left
    1 number: the evaluation

It learns to say what Stockfish said after thinking. Scores are compared as win
chances: +8 or +9 hardly matters, 0 or +1 matters a lot. The output is in our
engine's old centipawns, which are smaller than Stockfish's (SCALE below), so
that everything tuned for the old numbers still fits.
"""
import argparse, glob, os, struct, sys, time
import numpy as np
import torch

INPUTS, BUCKETS = 768, 8
QA, QB, OUT = 255, 64, 400     # the whole numbers the engine uses: see src/network.h
SF_WIN = 200.0                 # Stockfish's centipawns -> win chance: 1 / (1 + e^(-cp / SF_WIN))
OUR_WIN = 120.0                # the same for our engine's old evaluation (both measured on 196 positions)


def load(folder, limit):
    parts = sorted(glob.glob(os.path.join(folder, "part*.bin")))
    sizes = [os.path.getsize(p) // 32 for p in parts]
    share = min(1.0, limit / sum(sizes)) if limit else 1.0
    counts = [int(n * share) for n in sizes]
    data, at = torch.empty((sum(counts), 32), dtype=torch.uint8), 0
    for p, n in zip(parts, counts):    # straight into its place: the whole set is in memory only once
        with open(p, "rb") as f:
            f.readinto(memoryview(data[at:at + n].numpy()).cast("B"))
        at += n
    return data


class Net(torch.nn.Module):
    def __init__(self, hidden):
        super().__init__()
        self.input = torch.nn.EmbeddingBag(INPUTS, hidden, mode="sum")
        self.bias = torch.nn.Parameter(torch.zeros(hidden))
        self.output = torch.nn.Linear(2 * hidden, BUCKETS)
        with torch.no_grad():
            self.input.weight.uniform_(-0.05, 0.05)
            self.output.weight.uniform_(-0.03, 0.03)
            self.output.bias.zero_()

    def forward(self, active, bucket):
        ours, theirs, begins = active
        a = torch.clamp(self.input(ours, begins) + self.bias, 0, 1)
        b = torch.clamp(self.input(theirs, begins) + self.bias, 0, 1)
        return self.output(torch.cat([a * a, b * b], 1)).gather(1, bucket[:, None])[:, 0]   # times OUT = our centipawns


CONSTANTS = {}
def unpack(records):
    """32-byte records -> the numbers of the active inputs for both views (one long list, and
    where each position begins in it), the bucket, and the target."""
    device, n = records.device, records.shape[0]
    if not CONSTANTS:
        CONSTANTS["bits"] = torch.arange(8, device=device, dtype=torch.uint8)
        CONSTANTS["places"] = torch.arange(32, device=device)
    occupied = ((records[:, :8, None] >> CONSTANTS["bits"]) & 1).reshape(n, 64)           # 1 where a piece stands, a1 to h8
    row, square = occupied.nonzero(as_tuple=True)                                        # in the order of the pieces below
    count = occupied.sum(1, dtype=torch.long)
    nibbles = torch.stack([records[:, 8:24] & 15, records[:, 8:24] >> 4], 2).reshape(n, 32)
    piece = nibbles[CONSTANTS["places"] < count[:, None]].long()
    theirs, kind = piece >> 3, piece & 7
    mirror_us = torch.where(records[:, 26] % 8 > 3, 7, 0)[row]
    mirror_them = torch.where(records[:, 27] % 8 > 3, 7, 0)[row] ^ 56                     # they see the board from the other end
    a = (theirs * 6 + kind) * 64 + (square ^ mirror_us)
    b = ((1 - theirs) * 6 + kind) * 64 + (square ^ mirror_them)
    score = records[:, 24].float() + 256.0 * records[:, 25].to(torch.int8).float()
    return (a, b, count.cumsum(0) - count), (count - 2).clamp(0, 31) // 4, torch.sigmoid(score / SF_WIN)


def loss_of(net, records):
    active, bucket, target = unpack(records)
    return torch.mean(torch.abs(torch.sigmoid(net(active, bucket) * OUT / OUR_WIN) - target) ** 2.5)


def save(net, path):
    """Whole numbers, little-endian: "CHN1", hidden size, then input weights [768][hidden], their bias, output weights [8][2*hidden], their bias."""
    w = net.input.weight.detach().cpu().numpy()
    hidden = w.shape[1]
    q = lambda x, k: np.clip(np.round(x * k), -32767, 32767).astype("<i2")
    with open(path, "wb") as f:
        f.write(b"CHN1" + struct.pack("<I", hidden))
        f.write(q(w, QA).tobytes()); f.write(q(net.bias.detach().cpu().numpy(), QA).tobytes())
        f.write(q(net.output.weight.detach().cpu().numpy(), QB).tobytes())
        f.write(np.round(net.output.bias.detach().cpu().numpy() * QA * QB).astype("<i4").tobytes())


def evaluate_file(network_file, records):
    """What the engine should say for these records, calculated here from the same file."""
    raw = open(network_file, "rb").read()
    hidden, = struct.unpack("<I", raw[4:8])
    numbers = torch.from_numpy(np.frombuffer(raw, "<i2", offset=8, count=(INPUTS + 1 + 2 * BUCKETS) * hidden).astype(np.int64).copy())
    w, bias, out = numbers[:INPUTS * hidden].reshape(INPUTS, hidden), numbers[INPUTS * hidden:][:hidden], numbers[(INPUTS + 1) * hidden:].reshape(BUCKETS, 2 * hidden)
    out_bias = np.frombuffer(raw, "<i4", offset=len(raw) - 4 * BUCKETS).astype(np.int64)
    (a, b, begins), bucket, _ = unpack(records)
    ends = begins.tolist()[1:] + [len(a)]
    answers = []
    for i, (s, e) in enumerate(zip(begins.tolist(), ends)):
        x = torch.cat([(w[a[s:e]].sum(0) + bias).clamp(0, QA), (w[b[s:e]].sum(0) + bias).clamp(0, QA)])
        k = int(bucket[i]); total = int((x * x * out[k]).sum())
        answers.append(int((int(total / QA) + int(out_bias[k])) * OUT / (QA * QB)))
    return answers


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("data"); p.add_argument("output")
    p.add_argument("--hidden", type=int, default=512); p.add_argument("--steps", type=int, default=60000)
    p.add_argument("--batch", type=int, default=16384); p.add_argument("--limit", type=int, default=0)
    p.add_argument("--rate", type=float, default=1e-3); p.add_argument("--seed", type=int, default=1)
    o = p.parse_args()
    torch.manual_seed(o.seed)
    torch.set_float32_matmul_precision("high")
    data = load(o.data, o.limit)
    # The test positions: the last 1% of the file, never trained on. (Every position is in the file only once.)
    held = data[-max(20000, len(data) // 100):][:400000]
    data = data[: len(data) - max(20000, len(data) // 100)]
    print(f"{len(data):,} positions to learn from, {len(held):,} to test on", flush=True)
    data, held = data.cuda(), held.cuda()                                                # all of it fits on the graphics card
    net = Net(o.hidden).cuda()
    best = torch.optim.AdamW(net.parameters(), lr=o.rate, weight_decay=0.01, betas=(0.9, 0.999), fused=True)
    plan = torch.optim.lr_scheduler.LambdaLR(best, lambda s: min(1, s / 500) * (0.003 + 0.997 * 0.5 * (1 + np.cos(np.pi * min(1, s / o.steps)))))
    start, seen = time.time(), 0.0
    for step in range(1, o.steps + 1):
        loss = loss_of(net, data[torch.randint(len(data), (o.batch,), device="cuda")])
        best.zero_grad(set_to_none=True); loss.backward(); best.step(); plan.step()
        with torch.no_grad():                                                            # so that the whole numbers can't overflow
            net.output.weight.clamp_(-1.98, 1.98); net.input.weight.clamp_(-1.98, 1.98)
        seen += loss.detach()
        if step % max(1, o.steps // 20) == 0 or step == 200:
            with torch.no_grad():
                rows = [unpack(c) for c in held.split(50000)]
                out = torch.cat([torch.sigmoid(net(a, k) * OUT / OUR_WIN) for a, k, _ in rows])
                off = torch.abs(out - torch.cat([r[2] for r in rows])).mean().item()
            every = max(1, o.steps // 20)
            print(f"step {step:,}: loss {float(seen) / (200 if step == 200 else every):.5f}, off by {100 * off:.2f}% win chance on test positions, "
                  f"{step * o.batch / (time.time() - start) / 1e6:.2f}M positions/s, {time.time() - start:.0f} s", flush=True)
            seen = 0.0
            save(net, o.output)
    save(net, o.output)
