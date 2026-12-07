#!/usr/bin/env python3
"""Measures lumenis-diarize's diarization error rate on conversations made from LibriSpeech (ROADMAP 14.4).

    python3 scripts/diarization-corpus.py --program <lumenis-diarize> --models <folder> [--cache DIR] [--json FILE]

The recordings are LibriSpeech's test-clean (Panayotov et al., CC BY 4.0, https://www.openslr.org/12): six utterances
of each of eight readers (UTTERANCES), 6 MB of FLAC files, fetched from a Hugging Face copy of test-clean with one file
per utterance at a fixed revision into --cache (default $LUMENIS_DIARIZATION_CORPUS, else
~/.cache/cutthulhu/diarization-corpus), each checked by its SHA-256. Nothing is kept in the repository. Reading FLAC
needs the Python package soundfile (pip install soundfile). --files <folder> takes any <reader>/.../<name>.flac files
instead, unchecked (to try the script where the corpus cannot be fetched).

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
import json
import os
import random
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import wave

SKIP = 77
RATE = 16000
REVISION = "4ce3c2c3808c492a9b0761f7cd704b74e7c494f7"
URL = f"https://huggingface.co/datasets/JinchuanTian/librispeech-test-clean-plain-tts/resolve/{REVISION}/audio/"
# <reader>/<chapter>/<utterance>.flac and its SHA-256: eight readers, men and women, two to eight seconds each.
UTTERANCES = [
    ("1089/134686/1089-134686-0000.flac", "30885601173f96b0d8ddd020dc959b055c6c1582b85a33e3fcab8c4b08ed94c2"),
    ("1089/134686/1089-134686-0002.flac", "66277a3fa3df407261dc2a3ce685a7ceef19999ab0c10531bee5257cb64cb59d"),
    ("1089/134686/1089-134686-0004.flac", "5658bd6183a1360eca5f58d618ca2efbb5f1fdcd74332b849549e722cc65d6fe"),
    ("1089/134686/1089-134686-0005.flac", "e1de54742a0e04615bb7fb80ef9a613fc03ec91ed4f1548e8f0e96aac024361f"),
    ("1089/134686/1089-134686-0006.flac", "cd6c37cf12d5a9394fe1e997c2a068aa598a431a489d40279e2bbddbfc2436f5"),
    ("1089/134686/1089-134686-0007.flac", "c310a0558d2a9f3698a25675ce61c6ba1de232f2acb35ee8d096e504d0fe4299"),
    ("1188/133604/1188-133604-0000.flac", "4a10149395cb5af8aa5d04ef3adb49b3980baa93114d0851046e6343744b26cb"),
    ("1188/133604/1188-133604-0001.flac", "3022b442af790536b60f18abe88b5376418a208f2774547b8d9700d4ef00bb03"),
    ("1188/133604/1188-133604-0004.flac", "8c29126fd45deee12f8368556dd6847a03bde9ac2b1241110fe9391964bf8bc4"),
    ("1188/133604/1188-133604-0005.flac", "d94b8c28ac1fa90b2641f97e1e4e02c8b6d4de203b4f8c2fea00240a743afccf"),
    ("1188/133604/1188-133604-0010.flac", "22bda5e7b49d6964cb7cd63a32887eb2a06e537ff89f5130211bfabd10ea6b5b"),
    ("1188/133604/1188-133604-0014.flac", "23d118b9f76dcac8c2d5889e9a977a0560f21872337bd81fdbf9c0fa1544446a"),
    ("1320/122612/1320-122612-0001.flac", "0a79505430aa3995a69d287ed16f8368a889b652ff6f3f4f25c371e07f7f0a20"),
    ("1320/122612/1320-122612-0002.flac", "bcf8ec844960246ee63b0c22e95beef40dfc0b6e5efae89ac7a0d78e5afe0c9b"),
    ("1320/122612/1320-122612-0003.flac", "0c77177884f8558fe30c0c61ab80c1edd164f9a914fdeb0a60ccb7eaecb4b933"),
    ("1320/122612/1320-122612-0004.flac", "8d9a1195950140b1799204ed5d21577708d2398a0e7b3b5936dace5b03c66139"),
    ("1320/122612/1320-122612-0005.flac", "f2ae6c60e32d69c7afdafe54694fe4b52c0128d4c0b3021f9dc854c9e3611eb8"),
    ("1320/122612/1320-122612-0006.flac", "f5ce6e773df78fd026f5018e0b8c41566091876c562023760c01cbaaf18b4acb"),
    ("2300/131720/2300-131720-0000.flac", "84cb3f03857e7a68d5811c2f07f14725f8583a61d3a280816e30ec44956d8d7e"),
    ("2300/131720/2300-131720-0005.flac", "0a754ffc8d86480e82057e7c2e4d9d6cd6d9d35e5a919b1ccd5643d7bf088280"),
    ("2300/131720/2300-131720-0006.flac", "f027efc2156257442c4bfc0aa585f034bf9179655a0792b37c548da80dbe8520"),
    ("2300/131720/2300-131720-0008.flac", "46b7779e25462c3b4bddf3270e8cc1df50f7ba85b05d2a3e31ab7a93a53ee292"),
    ("2300/131720/2300-131720-0009.flac", "a868fd5692be3c0f6def24ea0db73441950bba8d00dacc5719cac55b53515226"),
    ("2300/131720/2300-131720-0010.flac", "2d53ef2e326793c1a564326614d9f2b9e3193c0429cbef200ca458918b23f198"),
    ("121/121726/121-121726-0000.flac", "81378fdb3e648b43efb1cb8c4f87da3fc9cfbe19c5dda97e9e7361c4a2470d2f"),
    ("121/121726/121-121726-0001.flac", "4d4459266056fcd052ced71563e093ecf74a420abfa3a402283fb6b8eb848441"),
    ("121/121726/121-121726-0002.flac", "5d461a2020d7c302d607d3b5a6a8f81a01d29e2b29041faccc7925ee098d6dc7"),
    ("121/121726/121-121726-0003.flac", "4ebfb6ebfc9dcc963e8d9c51b2ddce0d6c11f3113cea5ec0be40651c9b9872b2"),
    ("121/121726/121-121726-0004.flac", "44b0420506873ae701c23442188985b373540acd9d505718deffedb81cc2b22c"),
    ("121/121726/121-121726-0006.flac", "026df285b2c040506672ec0147d546d9581d6fab1e3a80f37a18fdae8f1adf85"),
    ("1221/135766/1221-135766-0002.flac", "1f02bae046f9567010f0163e8f204612fd1035a751383586a7aef6cb0fcc6e60"),
    ("1221/135766/1221-135766-0004.flac", "0c9ef992cd12b597219de360d086cd1638170c61640049fd3ebcb21918bf1009"),
    ("1221/135766/1221-135766-0007.flac", "c52eccd918531dd78a4ebea822faa6c7018c33781ac95b9865338e9738e4bfd8"),
    ("1221/135766/1221-135766-0013.flac", "afeb4a9850dd031ae25e8260d6589e7fda90b93d675e54dedaca1c6bf16bb6a8"),
    ("1221/135766/1221-135766-0014.flac", "9378d3b134dfadc2aec857f0a212c18c01e453de25643b3ef68a8705cd775814"),
    ("1221/135766/1221-135766-0015.flac", "01ec78f2b3c2b1f1324ae7d19be5ba20f39c48959fe22cd295ea59e232cd3c26"),
    ("1284/1180/1284-1180-0000.flac", "1b76cef86ab0f918aac7f576be7398f29bfa968e6c78bdf024c335faedd378f1"),
    ("1284/1180/1284-1180-0001.flac", "b44a1ad458675ba4d8d4dd6d4529d40fbc6fc63d27afce7877dc2024592b5414"),
    ("1284/1180/1284-1180-0002.flac", "d63c23000041a12d901979f70ea981048d509b37bbcfbf176f92089ce13c0c5b"),
    ("1284/1180/1284-1180-0003.flac", "e9850c58c0b066ec8eeceda7ded87ba42cb6823f69b935bfe5d3619c46fe166a"),
    ("1284/1180/1284-1180-0004.flac", "a1c1b8e7f39f808dd4ec7a0aa45a0204f27ce05818b524d3c9674eb4117f8209"),
    ("1284/1180/1284-1180-0005.flac", "846bd0e81db640e7ae56acc46b465a97e9820b3e3e2cff3c06a07e297d200a9c"),
    ("1580/141083/1580-141083-0000.flac", "59123e88017e4bf645e39506a878b5734b3d94fe990018de25b712ba881cf7a5"),
    ("1580/141083/1580-141083-0002.flac", "0c6462db43bf4400eb14dd29f67b5077013e4705a7ca72a77a8075ff041bd6cb"),
    ("1580/141083/1580-141083-0003.flac", "cf85e23cde64fbc080a6c713a0a9d5bc047092f2365b59fe11437dacec7e0985"),
    ("1580/141083/1580-141083-0004.flac", "30b322da14fed6218c8fb755c8ab009a72ff8c00088547e1ea3a2041ee1c73dc"),
    ("1580/141083/1580-141083-0007.flac", "56c1527baba36973638a2442a008d93d7210459baaf6b4f093d0ac50304458f7"),
    ("1580/141083/1580-141083-0008.flac", "bbb66a67d2298db02e682eb1d352fe3c0ee30c8aa51882135f84edfa043b589a"),
]

CONVERSATIONS = 6        # two each of two, three and four speakers
TURNS = 10               # turns in each conversation
COLLAR = 0.25            # seconds around each reference boundary that are not scored
FRAME = 0.01             # the scoring step, in seconds
SEED = 14                # the conversations are the same every run

# The limits: the first runs on the hosted runners (2026-12-07, Linux and macOS alike) gave 6.2% with the number of
# speakers given and 6.6% counted; about half as much again is allowed (docs/spec/diarization.md "Accuracy").
MAX_DER_GIVEN = 0.09
MAX_DER_COUNTED = 0.10


def default_cache():
    if os.environ.get("LUMENIS_DIARIZATION_CORPUS"):
        return os.environ["LUMENIS_DIARIZATION_CORPUS"]
    base = os.environ.get("XDG_CACHE_HOME") or os.path.join(os.path.expanduser("~"), ".cache")
    return os.path.join(base, "cutthulhu", "diarization-corpus")


def fetch(cache):
    """The corpus folder, each file downloaded once and checked by its hash every time."""
    for name, sha256 in UTTERANCES:
        path = os.path.join(cache, *name.split("/"))
        if not os.path.exists(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            # Four tries a few seconds apart: Hugging Face answers the odd request with a server error (CI, 2026-12-07).
            for attempt in range(4):
                try:
                    with urllib.request.urlopen(URL + name, timeout=120) as response:
                        data = response.read()
                    break
                except OSError as error:
                    refused = isinstance(error, urllib.error.HTTPError) and error.code < 500
                    if refused or attempt == 3:
                        print(f"diarization-corpus: cannot fetch {URL + name} ({error}); skipped")
                        sys.exit(SKIP)
                    time.sleep(5 * (attempt + 1))
            if hashlib.sha256(data).hexdigest() != sha256:
                sys.exit(f"diarization-corpus: {name} as fetched does not have the expected SHA-256")
            with open(path + ".part", "wb") as out:
                out.write(data)
            os.replace(path + ".part", path)
        with open(path, "rb") as f:
            if hashlib.sha256(f.read()).hexdigest() != sha256:
                sys.exit(f"diarization-corpus: {path} does not have the expected SHA-256; delete it to fetch it again")
    return cache


def utterances(folder):
    """{reader: [16 kHz mono samples as floats, ...]} from <reader>/.../<name>.flac files, in their names' order."""
    try:
        import soundfile
    except ImportError:
        print("diarization-corpus: soundfile is not installed (pip install soundfile); skipped")
        sys.exit(SKIP)
    found = []
    for root, _, names in os.walk(folder):
        found += [os.path.join(root, n) for n in names if n.endswith(".flac")]
    speakers = {}
    for path in sorted(found):
        samples, rate = soundfile.read(path, dtype="float32", always_2d=True)
        if rate != RATE:
            sys.exit(f"diarization-corpus: {path} is at {rate} Hz, not {RATE}")
        reader = os.path.relpath(path, folder).replace("\\", "/").split("/")[0]
        speakers.setdefault(reader, []).append([float(s[0]) for s in samples])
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
    parser.add_argument("--files", help="use the FLAC files in this folder (<reader>/.../<name>.flac) instead")
    parser.add_argument("--json", help="write every conversation's figures here")
    parser.add_argument("--max-der-given", type=float, default=MAX_DER_GIVEN)
    parser.add_argument("--max-der-counted", type=float, default=MAX_DER_COUNTED)
    parser.add_argument("--threshold", type=float, help="lumenis-diarize's --threshold (its own default otherwise)")
    args = parser.parse_args()
    if not os.path.exists(args.program):
        print(f"diarization-corpus: there is no {args.program}; skipped")
        sys.exit(SKIP)

    made = conversations(utterances(args.files or fetch(args.cache)))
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
