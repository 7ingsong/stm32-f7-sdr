import sys
from iqlib import DeviceClient

USAGE = """usage: python3 spectrum.py [rise N] [fall N] [smooth 0|1] [span wide|mid|8k|narrow]
  rise N    0..7, how fast a bin follows a rising level (0 = jump at once, higher = slower)
  fall N    0..7, how fast it falls back (higher = calmer noise)
  smooth    1 = average neighbouring bins (smoother line), 0 = sharper narrow signals
  span      wide = the whole +-32 kHz, mid = +-16 kHz, 8k = +-8 kHz (62.5 Hz resolution),
            narrow = +-3 kHz around the LO (7.8 Hz resolution)
  no arguments: show the current values"""


def main():
    args = sys.argv[1:]
    if len(args) % 2:
        sys.exit(USAGE)
    params = {}
    spans = {"wide": DeviceClient.SPAN_WIDE, "mid": DeviceClient.SPAN_MID, "8k": DeviceClient.SPAN_MID8, "narrow": DeviceClient.SPAN_NARROW}
    for name, value in zip(args[::2], args[1::2]):
        if name == "span":
            if value not in spans:
                sys.exit(USAGE)
            params["span"] = spans[value]
            continue
        limit = 1 if name == "smooth" else 7
        if name not in ("rise", "fall", "smooth") or not value.isdigit() or int(value) > limit:
            sys.exit(USAGE)
        params[name] = int(value)

    client = DeviceClient()
    rise, fall, smooth, span = client.set_spectrum(**params)
    print(f"rise {rise}, fall {fall}, smooth {int(smooth)}, span {next((k for k, v in spans.items() if v == span), span)}")
    client.close()


if __name__ == "__main__":
    main()
