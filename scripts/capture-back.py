#!/usr/bin/env python3
import base64
import json
import argparse
from urllib.request import urlopen
from PIL import Image

URL = "http://10.0.4.20/api/screen?display=1"
WIDTH = 160
HEIGHT = 80

def back_convert_b4_to_b8(data):
    i = 0
    j = 0
    b8_bytes = bytearray(len(data) * 2)

    while i < len(data):
        px1 = data[i] & 0x0F
        px2 = (data[i] >> 4) & 0x0F

        b8_bytes[j] = px1
        b8_bytes[j + 1] = px2

        i += 1
        j += 2

    return b8_bytes


def main():
    parser = argparse.ArgumentParser(description="Capture back screen")
    parser.add_argument("filename", help="Output file name")
    args = parser.parse_args()
    # Download API response
    with urlopen(URL, timeout=10) as response:
        response_data = response.read()

    encoded_data = response_data.decode("utf-8").strip()

    raw_data = base64.b64decode(encoded_data)

    expected_size = WIDTH * HEIGHT // 2
    if len(raw_data) != expected_size:
        raise ValueError(
            f"Expected {expected_size} bytes, got {len(raw_data)}"
        )

    pixels = back_convert_b4_to_b8(raw_data)

    pixels = bytes(pixel * 17 for pixel in pixels)

    image = Image.frombytes("L", (WIDTH, HEIGHT), pixels)
    image.save(args.filename)

    print(f"Saved {args.filename}")


if __name__ == "__main__":
    main()
