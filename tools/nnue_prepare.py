"""Converts the Lichess file into training records, with several workers at once.

    python tools/nnue_prepare.py <lichess_db_eval.jsonl.zst> <nnue_data.exe> <output folder> [workers] [part of the file, 0 to 1]

The file is a chain of blocks that can each be unpacked alone. Before each
stands a 12-byte note saying how long it is, so finding them all is quick. Each
worker unpacks its share and feeds it to its own nnue_data program. The file may
be cut off in the middle (only its beginning was downloaded): the last block
is then left out.
"""
import os, struct, subprocess, sys, threading, time
import zstandard


def find_blocks(path):
    blocks, size = [], os.path.getsize(path)
    with open(path, "rb") as f:
        at = 0
        while at + 12 <= size:
            f.seek(at)
            magic, length, block = struct.unpack("<III", f.read(12))
            assert magic == 0x184D2A50 and length == 4, "not the chain of blocks this expects"
            if at + 12 + block > size:
                break
            blocks.append((at + 12, block))
            at += 12 + block
    return blocks


def convert(path, program, out, blocks, result, i):
    p = subprocess.Popen([program, out], stdin=subprocess.PIPE, stderr=subprocess.PIPE, creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
    with open(path, "rb") as f:
        for at, length in blocks:
            f.seek(at)
            for piece in zstandard.ZstdDecompressor().read_to_iter(f.read(length)):
                p.stdin.write(piece)
    p.stdin.close()
    result[i] = [int(x) for x in p.stderr.read().split()]
    if p.wait() != 0:
        print(f"worker {i} failed: {out} isn't complete", flush=True)


if __name__ == "__main__":
    path, program, folder = (os.path.abspath(a) for a in sys.argv[1:4])
    workers = int(sys.argv[4]) if len(sys.argv) > 4 else 6
    share = float(sys.argv[5]) if len(sys.argv) > 5 else 1
    os.makedirs(folder, exist_ok=True)
    blocks = find_blocks(path)
    blocks = blocks[: max(1, int(len(blocks) * share))]
    start, result, threads = time.time(), [None] * workers, []
    for i in range(workers):
        # Every workers-th block, so each output file is a fair mix. A line can
        # run from one block into the next: then it's lost, a few hundred in all.
        threads.append(threading.Thread(target=convert, args=(path, program, os.path.join(folder, f"part{i}.bin"), blocks[i::workers], result, i)))
        threads[-1].start()
    for t in threads:
        t.join()
    if not all(r and len(r) == 6 for r in result):
        sys.exit("not finished: at least one worker failed")
    lines, kept, shallow, checks, noisy, bad = (sum(r[k] for r in result) for k in range(6))
    print(f"{len(blocks)} blocks, {lines:,} positions: kept {kept:,}, in check {checks:,}, best move captures {noisy:,}, "
          f"not deep enough {shallow:,}, unreadable {bad:,} ({time.time() - start:.0f} s)")
