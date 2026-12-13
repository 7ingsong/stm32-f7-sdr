"""Transmit a wav file as SSB from the host: audio -> 300..2800 Hz band-pass -> analytic signal (USB) or its
conjugate (LSB) -> 64 kS/s I/Q -> the board's DAC. The file loops until Ctrl+C.

usage: python3 tx_wav.py FILE.wav [--peak 0..1] [--lsb] [--freq HZ]
  --peak   I/Q amplitude, 1 = DAC full scale (default 0.9)
  --lsb    lower sideband (default upper)
  --freq   set the LO first (default: keep the current one)

The board's own receiver keeps running in RX/DX (python3 ptt.py duplex), so it can listen to the transmission
in the headphones. Needs numpy and scipy. Don't run other scripts on the serial port meanwhile.
"""
import argparse
import signal
import threading

import numpy as np
from scipy.io import wavfile
from scipy.signal import firwin, lfilter, resample_poly

from duplex import DuplexClient
from iqlib import CMD_IQ_STREAM_TX_STOP, DeviceClient, cf32_bytes_to_u12

FS = 64000                    # DAC sample rate
SSB_LO, SSB_HI = 300, 2800    # audio band, as the on-board SSB modulator (tools/gen_ssb_taps.py)
TAPS = 511


def make_iq(path, peak, lsb):
    rate, audio = wavfile.read(path)
    audio = audio.astype(np.float64)
    if audio.ndim > 1:
        audio = audio.mean(axis=1)  # stereo -> mono
    audio = resample_poly(audio, FS, rate)
    # Complex band-pass on the positive side only: band-limits and makes the single sideband in one step
    centre, half = (SSB_LO + SSB_HI) / 2, (SSB_HI - SSB_LO) / 2
    taps = firwin(TAPS, half, fs=FS) * np.exp(2j * np.pi * centre * np.arange(TAPS) / FS)
    iq = lfilter(taps, 1.0, audio)
    if lsb:
        iq = np.conj(iq)
    return (peak * iq / np.max(np.abs(iq))).astype(np.complex64)


class LoopSource:
    """The I/Q of the file, endlessly, in DAC words."""

    def __init__(self, iq):
        self.iq = iq
        self.pos = 0

    def get_iq(self, n):
        idx = (self.pos + np.arange(n)) % len(self.iq)
        self.pos = (self.pos + n) % len(self.iq)
        return cf32_bytes_to_u12(self.iq[idx].tobytes())


def main():
    parser = argparse.ArgumentParser(description="Transmit a wav file as SSB (loops until Ctrl+C)")
    parser.add_argument("wav")
    parser.add_argument("--peak", type=float, default=0.9, help="I/Q amplitude, 1 = DAC full scale (default 0.9)")
    parser.add_argument("--lsb", action="store_true", help="lower sideband (default upper)")
    parser.add_argument("--freq", type=int, help="set the LO in Hz first (default: keep the current one)")
    args = parser.parse_args()
    if not 0 < args.peak <= 1:
        parser.error("--peak must be in 0..1")

    iq = make_iq(args.wav, args.peak, args.lsb)
    source = LoopSource(iq)

    stop = threading.Event()
    signal.signal(signal.SIGINT, lambda *_: stop.set())
    signal.signal(signal.SIGTERM, lambda *_: stop.set())

    client = DeviceClient()
    client.ping()
    lo = client.set_frequency(args.freq)
    print(f"{args.wav}: {len(iq) / FS:.1f} s, {'LSB' if args.lsb else 'USB'}, peak {args.peak}, LO {lo} Hz. "
          f"Ctrl+C stops.", flush=True)

    client.start_tx()
    duplex = DuplexClient(client)  # one reader thread owns the port from here
    duplex.start()
    last_underrun = None
    try:
        pending = b""
        while not stop.is_set():
            # The reply says how much room the DAC FIFO has; fill it in frames of BS bytes (4 bytes a sample)
            bs, free, underrun, *_ = duplex.iq_stream_tx_info(payload=pending)
            pending = b""
            while free >= bs:
                duplex.send_iq_stream_tx(payload=source.get_iq(bs // 4))
                free -= bs
            if free >= 4:
                pending = source.get_iq(free // 4)  # goes with the next info request
            if underrun != last_underrun:
                print(f"dac_underrun={underrun}", flush=True)
                last_underrun = underrun
    finally:
        try:
            duplex.request(CMD_IQ_STREAM_TX_STOP)  # the DAC goes back to the on-board mic modulator
        finally:
            duplex.stop()
            client.close()
        print("TX stopped", flush=True)


if __name__ == "__main__":
    main()
