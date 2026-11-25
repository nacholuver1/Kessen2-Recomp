"""Loudness over time of a WAV capture, to check sound without listening.

Usage: python -I tools/py/wav_levels.py <file.wav> [seconds_per_row]

The runtime writes the SPU2 mix to the file named by PS2X_AUDIO_CAPTURE. This prints one row per
interval (default 5 s): peak and RMS as a percentage of full scale, and a bar. All-zero rows mean
the game was silent there; rows pinned at 100% peak mean clipping.
"""
import array, math, sys, wave


def main():
    path = sys.argv[1]
    step = float(sys.argv[2]) if len(sys.argv) > 2 else 5.0
    with wave.open(path, 'rb') as w:
        channels, width, rate, frames = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        assert width == 2, f'{path}: expected 16-bit samples, got {width * 8}-bit'
        print(f'{path}: {channels} ch, {rate} Hz, {frames / rate:.1f} s')
        per_row = int(rate * step)
        t, loud_rows, rows = 0.0, 0, 0
        while True:
            raw = w.readframes(per_row)
            if not raw:
                break
            a = array.array('h')
            a.frombytes(raw[:len(raw) // 2 * 2])
            if sys.byteorder == 'big':
                a.byteswap()
            peak = max((abs(x) for x in a), default=0) / 32768.0
            rms = math.sqrt(sum(x * x for x in a) / max(1, len(a))) / 32768.0
            rows += 1
            loud_rows += rms > 0.001
            print(f'{t:7.1f}s  peak {peak * 100:5.1f}%  rms {rms * 100:5.2f}%  ' + '#' * int(min(1.0, rms * 4) * 40))
            t += step
        print(f'{loud_rows} of {rows} intervals have sound')


if __name__ == '__main__':
    main()
