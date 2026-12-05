#!/usr/bin/env python3
"""Checks a packaged whisper-cli: it transcribes speech with the bundled model (docs/spec/transcripts.md).

    python3 scripts/check-whisper.py --cli <whisper-cli> --model <ggml-base.bin>

The speech is made by the operating system's own synthesiser, so nothing is downloaded: `say` on macOS, SAPI
(System.Speech) on Windows, espeak-ng on Linux (apt-get install espeak-ng). It is written as a 16 kHz mono WAV file,
whisper-cli's input, and the transcript must hold the words "hello" and "test". The backend whisper-cli used (Metal,
Vulkan or the CPU) is printed from its log. Exits non-zero when anything fails.
"""
import argparse
import os
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

SENTENCE = "Hello world. This is a test of the transcription engine."


def speak(path):
    """The sentence as a WAV file at whatever rate the synthesiser makes."""
    system = platform.system()
    if system == "Darwin":
        subprocess.run(["say", "--file-format=WAVE", "--data-format=LEI16@16000", "-o", path, SENTENCE], check=True)
    elif system == "Windows":
        script = (
            "Add-Type -AssemblyName System.Speech;"
            "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer;"
            "$f = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, "
            "[System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono);"
            f"$s.SetOutputToWaveFile('{path}', $f); $s.Speak('{SENTENCE}'); $s.Dispose()"
        )
        subprocess.run(["powershell", "-NoProfile", "-Command", script], check=True)
    else:
        tool = shutil.which("espeak-ng") or shutil.which("espeak")
        if not tool:
            sys.exit("check-whisper: install espeak-ng to make the test speech")
        subprocess.run([tool, "-w", path, SENTENCE], check=True)


def to_16k_mono(source, target):
    """Rewrites a 16-bit PCM WAV file as 16 kHz mono (linear interpolation; enough for speech)."""
    with wave.open(source, "rb") as w:
        channels, width, rate, frames = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        data = w.readframes(frames)
    if width != 2:
        sys.exit(f"check-whisper: the synthesiser wrote {8 * width}-bit samples, not 16")
    samples = struct.unpack(f"<{len(data) // 2}h", data)
    mono = [sum(samples[i:i + channels]) / channels for i in range(0, len(samples), channels)]
    out_count = int(len(mono) * 16000 / rate)
    out = []
    for i in range(out_count):
        x = i * rate / 16000
        j = int(x)
        a = mono[min(j, len(mono) - 1)]
        b = mono[min(j + 1, len(mono) - 1)]
        out.append(int(a + (b - a) * (x - j)))
    with wave.open(target, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(struct.pack(f"<{len(out)}h", *out))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cli", required=True, help="the packaged whisper-cli")
    parser.add_argument("--model", required=True, help="the packaged ggml-base.bin")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        spoken = os.path.join(tmp, "spoken.wav")
        speech = os.path.join(tmp, "speech.wav")
        speak(spoken)
        to_16k_mono(spoken, speech)
        result = subprocess.run([args.cli, "-m", args.model, "-f", speech, "-l", "en", "-nt"],
                                capture_output=True, text=True, timeout=600)
        log = result.stderr
        for line in log.splitlines():
            if any(k in line.lower() for k in ("backend", "vulkan", "metal", "gpu")):
                print("check-whisper:", line.strip())
        text = result.stdout.strip()
        print("check-whisper: transcript:", text)
        if result.returncode != 0:
            print(log[-3000:])
            sys.exit(f"check-whisper: whisper-cli failed ({result.returncode})")
        words = text.lower()
        if "hello" not in words or "test" not in words:
            sys.exit("check-whisper: the transcript does not hold 'hello' and 'test'")
    print("check-whisper: ok")


if __name__ == "__main__":
    main()
