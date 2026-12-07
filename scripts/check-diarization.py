#!/usr/bin/env python3
"""Checks a packaged lumenis-diarize: it tells two voices apart with the bundled models (ROADMAP Phase 14).

    python3 scripts/check-diarization.py --program <lumenis-diarize> --models <folder>

The speech is made by the operating system's own synthesiser, so nothing is downloaded: `say` on macOS, SAPI
(System.Speech) on Windows, espeak-ng on Linux (apt-get install espeak-ng), each with a man's and a woman's voice.
Voice A speaks, then voice B, then voice A again, with a pause between; the recording is written as a 16 kHz mono WAV
file, lumenis-diarize's input. Run twice, with two speakers asked for and with the number left to the engine, the
speech of the first and last turns must be one speaker and the middle turn the other. Exits non-zero when anything
fails.
"""
import argparse
import json
import os
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

TURNS = [
    ("A", "Good morning. Thank you for coming in today to talk about the new film and how it was made."),
    ("B", "Thanks for having me. We shot most of it at night, on the coast, over about six weeks last winter."),
    ("A", "That sounds hard. What was the most difficult scene to get right, and why did it take so long?"),
]
RATE = 16000
PAUSE = 0.8  # seconds of silence between turns


def mac_voices():
    """A man's and a woman's English voice from `say -v ?`, preferring the usual ones."""
    listing = subprocess.run(["say", "-v", "?"], capture_output=True, text=True, check=True).stdout
    names = [line.split()[0] for line in listing.splitlines() if "en_" in line]
    pick = lambda wanted: next((w for w in wanted if w in names), None)
    a = pick(["Daniel", "Alex", "Fred", "Tom", "Oliver"])
    b = pick(["Samantha", "Karen", "Moira", "Tessa", "Victoria"])
    if not a or not b:
        sys.exit(f"check-diarization: no two English voices among {names}")
    return {"A": a, "B": b}


def speak(voice_key, text, path, voices):
    """One turn as a WAV file, at whatever rate the synthesiser makes."""
    system = platform.system()
    if system == "Darwin":
        subprocess.run(["say", "-v", voices[voice_key], "--file-format=WAVE", "--data-format=LEI16@16000", "-o", path,
                        text], check=True)
    elif system == "Windows":
        gender = "Male" if voice_key == "A" else "Female"
        script = (
            "Add-Type -AssemblyName System.Speech;"
            "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer;"
            f"$s.SelectVoiceByHints([System.Speech.Synthesis.VoiceGender]::{gender});"
            "$f = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, "
            "[System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono);"
            f"$s.SetOutputToWaveFile('{path}', $f); $s.Speak('{text}'); $s.Dispose()"
        )
        subprocess.run(["powershell", "-NoProfile", "-Command", script], check=True)
    else:
        tool = shutil.which("espeak-ng") or shutil.which("espeak")
        if not tool:
            sys.exit("check-diarization: install espeak-ng to make the test speech")
        variant = "en-us+m3" if voice_key == "A" else "en-us+f4"
        subprocess.run([tool, "-v", variant, "-w", path, text], check=True)


def mono_16k(path):
    """A 16-bit PCM WAV file's samples as 16 kHz mono (linear interpolation; enough for speech)."""
    with wave.open(path, "rb") as w:
        channels, width, rate, frames = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        data = w.readframes(frames)
    if width != 2:
        sys.exit(f"check-diarization: the synthesiser wrote {8 * width}-bit samples, not 16")
    samples = struct.unpack(f"<{len(data) // 2}h", data)
    mono = [sum(samples[i:i + channels]) / channels for i in range(0, len(samples), channels)]
    out = []
    for i in range(int(len(mono) * RATE / rate)):
        x = i * rate / RATE
        j = int(x)
        a = mono[min(j, len(mono) - 1)]
        b = mono[min(j + 1, len(mono) - 1)]
        out.append(int(a + (b - a) * (x - j)))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--program", required=True, help="the packaged lumenis-diarize")
    parser.add_argument("--models", required=True, help="the folder with the packaged models")
    args = parser.parse_args()
    voices = mac_voices() if platform.system() == "Darwin" else {}
    with tempfile.TemporaryDirectory() as tmp:
        recording, turns, at = [], [], 0.0
        for i, (key, text) in enumerate(TURNS):
            spoken = os.path.join(tmp, f"turn{i}.wav")
            speak(key, text, spoken, voices)
            samples = mono_16k(spoken)
            turns.append((key, at, at + len(samples) / RATE))
            recording += samples + [0] * int(PAUSE * RATE)
            at += len(samples) / RATE + PAUSE
        path = os.path.join(tmp, "conversation.wav")
        with wave.open(path, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(struct.pack(f"<{len(recording)}h", *recording))
        for asked in (["--speakers", "2"], []):
            result = subprocess.run([args.program, "--segmentation", os.path.join(args.models, "pyannote-segmentation-3.0.onnx"),
                                     "--embedding", os.path.join(args.models, "3dspeaker-campplus-zh-en.onnx"), *asked, path],
                                    capture_output=True, text=True, timeout=600)
            if result.returncode != 0:
                print(result.stderr[-3000:])
                sys.exit(f"check-diarization: lumenis-diarize failed ({result.returncode})")
            check(turns, json.loads(result.stdout), "two speakers asked for" if asked else "speakers counted")
    print("check-diarization: ok")


def check(turns, found, how):
    """The turns A, B, A found as one speaker, another, then the first again."""
    print(f"check-diarization ({how}): turns:", [(k, round(s, 2), round(e, 2)) for k, s, e in turns])
    print(f"check-diarization ({how}): segments:", [(s["speaker"], s["start"], s["end"]) for s in found["segments"]])

    # Each turn's speaker: the one whose segments cover most of it.
    def speaker_of(start, end):
        cover = {}
        for s in found["segments"]:
            overlap = min(end, s["end"]) - max(start, s["start"])
            if overlap > 0:
                cover[s["speaker"]] = cover.get(s["speaker"], 0.0) + overlap
        if not cover or max(cover.values()) < 0.5 * (end - start):
            sys.exit(f"check-diarization ({how}): the turn from {start:.2f} to {end:.2f} s is mostly not found as speech")
        return max(cover, key=cover.get)

    first, middle, last = (speaker_of(s, e) for _, s, e in turns)
    if first != last or first == middle:
        sys.exit(f"check-diarization ({how}): the turns were given speakers {first}, {middle}, {last}; expected A, B, A")


if __name__ == "__main__":
    main()
