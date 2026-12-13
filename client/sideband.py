import sys
from iqlib import DeviceClient

NAMES = {"usb": DeviceClient.SIDEBAND_USB, "lsb": DeviceClient.SIDEBAND_LSB, "am": DeviceClient.SIDEBAND_AM}

# Sideband of the on-board SSB receiver (headphones) and transmitter (mic): python3 sideband.py usb|lsb;
# am: AM reception (the transmitter keeps its sideband); no argument: show it. (The GNU Radio flowgraphs pick their own sideband.)
def main():
    if len(sys.argv) > 2 or (len(sys.argv) == 2 and sys.argv[1] not in NAMES):
        sys.exit("usage: python3 sideband.py [usb|lsb|am]")

    client = DeviceClient()
    sb = client.set_sideband(NAMES[sys.argv[1]] if len(sys.argv) == 2 else None)
    print({v: k.upper() for k, v in NAMES.items()}[sb])
    client.close()


if __name__ == "__main__":
    main()
