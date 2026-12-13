# STM32F722 SDR

A small HF SDR transceiver: a Tayloe (74CBTLV3253) quadrature mixer for RX and TX, a Si5351 local oscillator
and an STM32F722. It streams 64 kS/s I/Q to and from a PC over USB, and works standalone too: an on-board SSB
receiver and transmitter, a 3.5" TFT with spectrum and waterfall, and an encoder.

![Board in duplex](docs/images/board-duplex.jpg)

| | |
|---|---|
| ![Board](docs/images/board-top.jpg) | ![Display, duplex](docs/images/display-duplex.jpg) |

![Bench, receiving](docs/images/bench-rx.jpg)

## Features

- I/Q over USB CDC at 64 kS/s, full duplex (GNU Radio flowgraphs in `client/`)
- On-board SSB: receiver to the headphones, transmitter from the mic, USB/LSB
- TFT spectrum and waterfall: +-32, +-16, +-8 or +-3 kHz around the LO, 7.8 Hz bins in the narrower spans
- Encoder: tune, step, volume, mic gain, USB/LSB/AM; long push toggles RX/TX
- Frequency, step, volume, mic gain, mode and span are saved in flash and restored at power-up

## Build and flash

```
git clone --recursive https://github.com/7ingsong/stm32-f7-sdr.git
make            # release build (arm-none-eabi-gcc, CMake)
make upload     # ST-Link + OpenOCD
```

CMake options: `-DBOARD_HSE_HZ=...` (MCU clock source), `-DTFT_LANDSCAPE=ON` (480 px wide spectrum, rolling
waterfall).

## Client

Python 3 with `pyserial` (`numpy`/`scipy` for `tx_wav.py`), run from `client/`:

| Script | |
|---|---|
| `ptt.py on\|off\|duplex` | on-board radio mode |
| `volume.py`, `mic_gain.py`, `sideband.py` | headphone volume, mic gain, USB/LSB/AM |
| `spectrum.py span wide\|mid\|8k\|narrow` | TFT spectrum span and smoothing |
| `tx_wav.py FILE.wav` | transmit a wav file as SSB |
| `duplex.py` + `radio_iq_rx_ssb.py`, `radio_iq_tx_ssb.py` | I/Q both ways with GNU Radio |
