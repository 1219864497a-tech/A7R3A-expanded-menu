"""Generate mechanical shutter sounds as 48 kHz / 16-bit / mono WAV.

Each file is a short click shaped like a real shutter: a bright noise burst for
the mirror slap, a short gap, then a softer second click for the curtain.
"""

import math
import random
import struct
import wave

RATE = 48000


def write_wav(path, samples):
    data = b"".join(struct.pack("<h", max(-32767, min(32767, int(s * 32767)))) for s in samples)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(data)


def burst(dur, amp, decay, noise_mix, tone_hz):
    n = int(RATE * dur)
    out = []
    prev = 0.0
    for i in range(n):
        t = i / RATE
        env = math.exp(-t * decay)
        noise = random.uniform(-1.0, 1.0)
        # one-pole low pass takes the harsh edge off the noise
        prev = prev * 0.6 + noise * 0.4
        tone = math.sin(2 * math.pi * tone_hz * t)
        out.append(amp * env * (noise_mix * prev + (1 - noise_mix) * tone))
    return out


def silence(dur):
    return [0.0] * int(RATE * dur)


def click(amp=0.85, decay=70.0, tone=1400.0, noise=0.85):
    return burst(0.055, amp, decay, noise, tone)


def shutter(single=False):
    s = click(0.9, 90.0, 1500.0, 0.9)
    if single:
        return s
    s += silence(0.045)
    s += click(0.55, 60.0, 900.0, 0.75)
    s += silence(0.02)
    s += burst(0.03, 0.35, 120.0, 0.6, 600.0)
    return s


def beep(freq=1200.0, dur=0.08, amp=0.5):
    n = int(RATE * dur)
    out = []
    for i in range(n):
        t = i / RATE
        env = min(1.0, t * 200.0) * math.exp(-t * 12.0)
        out.append(amp * env * math.sin(2 * math.pi * freq * t))
    return out


def main():
    base = r"D:\SHUTTER_SFX"
    write_wav(base + r"\10_shutter_dslr.wav", shutter())
    write_wav(base + r"\11_shutter_single.wav", shutter(single=True))
    write_wav(base + r"\12_beep.wav", beep())
    write_wav(base + r"\13_shutter_loud.wav", [min(1.0, x * 1.6) for x in shutter()])
    print("synthetic shutter sounds written")


if __name__ == "__main__":
    main()
