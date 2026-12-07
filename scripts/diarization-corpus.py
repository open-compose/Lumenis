#!/usr/bin/env python3
"""Measures lumenis-diarize's diarization error rate on conversations made from LibriSpeech (ROADMAP 14.4).

    python3 scripts/diarization-corpus.py --program <lumenis-diarize> --models <folder> [--cache DIR] [--json FILE]

The recordings are LibriSpeech's (Panayotov et al., CC BY 4.0, https://www.openslr.org/12): the 73 utterances of
Hugging Face's librispeech_asr_dummy, one Parquet file of 9 MB, fetched at a fixed revision into --cache (default
$LUMENIS_DIARIZATION_CORPUS, else ~/.cache/cutthulhu/diarization-corpus) and checked by its SHA-256. Nothing is kept
in the repository. Reading it needs the Python packages pyarrow and soundfile (pip install pyarrow soundfile).

From them the script makes CONVERSATIONS conversations of two to four speakers, the same ones each run: turns of one or
two utterances by a speaker other than the last one's, with pauses of a quarter to a whole second, written as 16 kHz
mono WAV files. Each utterance's speech, found by its loudness, is a reference turn. lumenis-diarize runs on each twice,
with the number of speakers given and with it left to the engine, as the Transcript setting's Number of Speakers does.

The diarization error rate is the usual one (NIST's): missed speech, false alarms and speech given the wrong speaker,
over the reference speech, with each found speaker mapped to the reference speaker it overlaps most (one to one, by the
Hungarian method) and a quarter second around each reference boundary not scored. It is worked out over all the
conversations together, for each way of running.

Exits 1 when either rate is above its limit (--max-der-given, --max-der-counted; docs/spec/diarization.md "Accuracy"
says where they come from), 77 when the corpus cannot be fetched or read here (so ctest reports the test as skipped),
0 otherwise. --json writes every conversation's figures.
"""
import argparse
import hashlib
import io
import json
import os
import random
import struct
import subprocess
import sys
import tempfile
import urllib.request
import wave

SKIP = 77
RATE = 16000
REVISION = "5be91486e11a2d616f4ec5db8d3fd248585ac07a"
URL = ("https://huggingface.co/datasets/hf-internal-testing/librispeech_asr_dummy/resolve/"
       f"{REVISION}/clean/validation-00000-of-00001.parquet")
SHA256 = "4e69a06fa5edc90921e5e7e39a7084881f8b3ed9c805c574f4f39c6fde27c603"
FILE = "librispeech_asr_dummy-clean-validation.parquet"

CONVERSATIONS = 6        # two each of two, three and four speakers
TURNS = 10               # turns in each conversation
COLLAR = 0.25            # seconds around each reference boundary that are not scored
FRAME = 0.01             # the scoring step, in seconds
SEED = 14                # the conversations are the same every run

# The limits: provisional until the first runs on the hosted runners set them (docs/spec/diarization.md "Accuracy").
MAX_DER_GIVEN = 0.5
MAX_DER_COUNTED = 0.6


def default_cache():
    if os.environ.get("LUMENIS_DIARIZATION_CORPUS"):
        return os.environ["LUMENIS_DIARIZATION_CORPUS"]
    base = os.environ.get("XDG_CACHE_HOME") or os.path.join(os.path.expanduser("~"), ".cache")
    return os.path.join(base, "cutthulhu", "diarization-corpus")


def fetch(cache):
    """The Parquet file, downloaded once and checked by its hash every time."""
    path = os.path.join(cache, FILE)
    if not os.path.exists(path):
        os.makedirs(cache, exist_ok=True)
        print(f"diarization-corpus: fetching {URL}")
        try:
            with urllib.request.urlopen(URL, timeout=120) as response:
                data = response.read()
        except OSError as error:
            print(f"diarization-corpus: cannot fetch the corpus ({error}); skipped")
            sys.exit(SKIP)
        if hashlib.sha256(data).hexdigest() != SHA256:
            sys.exit("diarization-corpus: the corpus fetched does not have the expected SHA-256")
        with open(path + ".part", "wb") as out:
            out.write(data)
        os.replace(path + ".part", path)
    with open(path, "rb") as f:
        if hashlib.sha256(f.read()).hexdigest() != SHA256:
            sys.exit(f"diarization-corpus: {path} does not have the expected SHA-256; delete it to fetch it again")
    return path


def utterances(path):
    """{speaker id: [16 kHz mono samples as floats, ...]} from the Parquet file, in its order."""
    try:
        import pyarrow.parquet as pq
        import soundfile
    except ImportError as error:
        print(f"diarization-corpus: {error.name} is not installed (pip install pyarrow soundfile); skipped")
        sys.exit(SKIP)
    table = pq.read_table(path, columns=["audio", "speaker_id", "id"]).to_pylist()
    speakers = {}
    for row in table:
        samples, rate = soundfile.read(io.BytesIO(row["audio"]["bytes"]), dtype="float32", always_2d=True)
        if rate != RATE:
            sys.exit(f"diarization-corpus: {row['id']} is at {rate} Hz, not {RATE}")
        speakers.setdefault(row["speaker_id"], []).append([float(s[0]) for s in samples])
    return speakers


def speech_span(samples):
    """The first and last sample of an utterance's speech: 20 ms blocks louder than 3% of its loudest block."""
    block = RATE // 50
    levels = [sum(x * x for x in samples[i:i + block]) / block for i in range(0, len(samples) - block + 1, block)]
    if not levels:
        return 0, len(samples)
    floor = max(levels) * 0.03 ** 2
    loud = [i for i, level in enumerate(levels) if level > floor]
    return loud[0] * block, (loud[-1] + 1) * block


def conversations(speakers):
    """[(samples, [(speaker, start s, end s), ...], speaker count), ...], made the same way every run."""
    rng = random.Random(SEED)
    ids = sorted(s for s, utts in speakers.items() if len(utts) >= 2)
    if len(ids) < 2:
        sys.exit(f"diarization-corpus: the corpus has {len(ids)} speakers with two utterances or more; 2 are needed")
    next_utt = {s: 0 for s in ids}
    made = []
    for c in range(CONVERSATIONS):
        count = min(2 + c // 2, len(ids))
        chosen = rng.sample(ids, count)
        samples, turns, last = [], [], None
        # Every speaker speaks: the first turns go round them, the rest are drawn.
        order = chosen[:]
        rng.shuffle(order)
        while len(order) < TURNS:
            order.append(rng.choice([s for s in chosen if s != order[-1]]))
        for speaker in order:
            if speaker == last:
                continue
            last = speaker
            for _ in range(rng.choice([1, 2])):
                utts = speakers[speaker]
                utt = utts[next_utt[speaker] % len(utts)]
                next_utt[speaker] += 1
                begin, end = speech_span(utt)
                at = len(samples)
                turns.append((speaker, (at + begin) / RATE, (at + end) / RATE))
                samples += utt
            samples += [0.0] * int(rng.uniform(0.25, 1.0) * RATE)
        made.append((samples, merge(turns), count))
    return made


def merge(turns):
    """One speaker's consecutive reference turns as one."""
    merged = []
    for speaker, start, end in turns:
        if merged and merged[-1][0] == speaker:
            merged[-1] = (speaker, merged[-1][1], end)
        else:
            merged.append((speaker, start, end))
    return merged


def write_wav(path, samples):
    clipped = [max(-32768, min(32767, int(round(s * 32767)))) for s in samples]
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(struct.pack(f"<{len(clipped)}h", *clipped))


def hungarian(cost):
    """The assignment of rows to columns of a square cost matrix with the least total cost: [column of each row]."""
    n = len(cost)
    inf = float("inf")
    u, v, p, way = [0.0] * (n + 1), [0.0] * (n + 1), [0] * (n + 1), [0] * (n + 1)
    for i in range(1, n + 1):
        p[0], j0 = i, 0
        minv, used = [inf] * (n + 1), [False] * (n + 1)
        while True:
            used[j0] = True
            i0, delta, j1 = p[j0], inf, 0
            for j in range(1, n + 1):
                if not used[j]:
                    cur = cost[i0 - 1][j - 1] - u[i0] - v[j]
                    if cur < minv[j]:
                        minv[j], way[j] = cur, j0
                    if minv[j] < delta:
                        delta, j1 = minv[j], j
            for j in range(n + 1):
                if used[j]:
                    u[p[j]] += delta
                    v[j] -= delta
                else:
                    minv[j] -= delta
            j0 = j1
            if p[j0] == 0:
                break
        while j0:
            j1 = way[j0]
            p[j0] = p[j1]
            j0 = j1
    assignment = [0] * n
    for j in range(1, n + 1):
        if p[j]:
            assignment[p[j] - 1] = j - 1
    return assignment


def score(turns, segments, duration):
    """{"speech", "missed", "falseAlarm", "confusion"} in seconds, scored in FRAME steps outside the collars."""
    frames = int(duration / FRAME) + 1
    reference, found, scored = [None] * frames, [None] * frames, [True] * frames
    for speaker, start, end in turns:
        for f in range(int(start / FRAME), min(frames, int(end / FRAME))):
            reference[f] = speaker
        for edge in (start, end):
            for f in range(max(0, int((edge - COLLAR) / FRAME)), min(frames, int((edge + COLLAR) / FRAME))):
                scored[f] = False
    for s in sorted(segments, key=lambda s: s["start"]):
        for f in range(int(s["start"] / FRAME), min(frames, int(s["end"] / FRAME))):
            if found[f] is None:
                found[f] = s["speaker"]
    refs = sorted({r for r in reference if r is not None})
    hyps = sorted({h for h in found if h is not None})
    n = max(len(refs), len(hyps), 1)
    overlap = [[0] * n for _ in range(n)]
    for f in range(frames):
        if scored[f] and reference[f] is not None and found[f] is not None:
            overlap[hyps.index(found[f])][refs.index(reference[f])] += 1
    assignment = hungarian([[-x for x in row] for row in overlap])
    mapped = {hyps[i]: refs[assignment[i]] for i in range(len(hyps)) if assignment[i] < len(refs)}
    counts = {"speech": 0, "missed": 0, "falseAlarm": 0, "confusion": 0}
    for f in range(frames):
        if not scored[f]:
            continue
        r, h = reference[f], found[f]
        if r is not None:
            counts["speech"] += 1
            if h is None:
                counts["missed"] += 1
            elif mapped.get(h) != r:
                counts["confusion"] += 1
        elif h is not None:
            counts["falseAlarm"] += 1
    return {k: round(v * FRAME, 2) for k, v in counts.items()}


def rate(totals):
    errors = totals["missed"] + totals["falseAlarm"] + totals["confusion"]
    return errors / totals["speech"] if totals["speech"] else 1.0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--program", required=True, help="lumenis-diarize")
    parser.add_argument("--models", required=True, help="the folder with the two models")
    parser.add_argument("--cache", default=default_cache(), help="where the corpus is kept")
    parser.add_argument("--parquet", help="use this Parquet file of the same columns instead of the corpus")
    parser.add_argument("--json", help="write every conversation's figures here")
    parser.add_argument("--max-der-given", type=float, default=MAX_DER_GIVEN)
    parser.add_argument("--max-der-counted", type=float, default=MAX_DER_COUNTED)
    parser.add_argument("--threshold", type=float, help="lumenis-diarize's --threshold (its own default otherwise)")
    args = parser.parse_args()
    if not os.path.exists(args.program):
        print(f"diarization-corpus: there is no {args.program}; skipped")
        sys.exit(SKIP)

    made = conversations(utterances(args.parquet or fetch(args.cache)))
    report = {"conversations": [], "totals": {}}
    totals = {how: {"speech": 0, "missed": 0, "falseAlarm": 0, "confusion": 0} for how in ("given", "counted")}
    with tempfile.TemporaryDirectory() as tmp:
        for n, (samples, turns, count) in enumerate(made):
            path = os.path.join(tmp, f"conversation{n}.wav")
            write_wav(path, samples)
            entry = {"speakers": count, "seconds": round(len(samples) / RATE, 2),
                     "turns": [[str(s), round(a, 2), round(b, 2)] for s, a, b in turns]}
            for how in ("given", "counted"):
                command = [args.program, "--segmentation", os.path.join(args.models, "pyannote-segmentation-3.0.onnx"),
                           "--embedding", os.path.join(args.models, "3dspeaker-campplus-zh-en.onnx")]
                if how == "given":
                    command += ["--speakers", str(count)]
                if args.threshold is not None:
                    command += ["--threshold", str(args.threshold)]
                run = subprocess.run(command + [path], capture_output=True, text=True, timeout=900)
                if run.returncode != 0:
                    print(run.stderr[-3000:])
                    sys.exit(f"diarization-corpus: lumenis-diarize failed ({run.returncode}) on conversation {n}")
                found = json.loads(run.stdout)
                figures = score(turns, found["segments"], len(samples) / RATE)
                for k in figures:
                    totals[how][k] += figures[k]
                entry[how] = dict(figures, der=round(rate(figures), 4), found=found["speakers"])
                print(f"diarization-corpus: conversation {n} ({count} speakers, {entry['seconds']} s), "
                      f"{'speakers given' if how == 'given' else 'speakers counted'}: DER {rate(figures):.1%}, "
                      f"{found['speakers']} found")
            report["conversations"].append(entry)

    failed = False
    for how, limit in (("given", args.max_der_given), ("counted", args.max_der_counted)):
        der = rate(totals[how])
        report["totals"][how] = dict({k: round(v, 2) for k, v in totals[how].items()}, der=round(der, 4))
        t = totals[how]
        print(f"diarization-corpus: speakers {how}: DER {der:.1%} (missed {t['missed']:.1f} s, false alarm "
              f"{t['falseAlarm']:.1f} s, confusion {t['confusion']:.1f} s of {t['speech']:.1f} s), limit {limit:.0%}")
        failed |= der > limit
    if args.json:
        with open(args.json, "w") as out:
            json.dump(report, out, indent=1)
    if failed:
        sys.exit("diarization-corpus: the diarization error rate is above its limit")
    print("diarization-corpus: ok")


if __name__ == "__main__":
    main()
