"""Convert a Radiance equirectangular HDRI to packed linear RGBE mip levels."""
import math
import struct
import sys
from pathlib import Path


def read(path, w, h):
    with path.open("rb") as f:
        while f.readline().strip():
            pass
        axis_y, height, axis_x, width = f.readline().split()
        assert axis_y == b"-Y" and axis_x == b"+X"
        width, height = int(width), int(height)
        rows = []
        for y in range(height):
            a, b, hi, lo = f.read(4)
            assert a == 2 and b == 2 and (hi << 8) + lo == width
            channels = []
            for _ in range(4):
                channel = bytearray()
                while len(channel) < width:
                    packet = f.read(1)[0]
                    if packet > 128:
                        channel.extend(f.read(1) * (packet - 128))
                    elif packet:
                        channel.extend(f.read(packet))
                    else:
                        raise ValueError("Invalid RLE packet")
                channels.append(channel)
            if (y + 1) * h // height != y * h // height:
                rows.extend(tuple(channel[min(width - 1, int((x + .5) * width / w))] for channel in channels) for x in range(w))
    assert len(rows) == w * h
    return rows


def linear(p):
    scale = math.ldexp(1.0, p[3] - 136) if p[3] else 0
    return tuple(c * scale for c in p[:3])


def encode(p):
    top = max(p)
    if top <= 1e-32:
        return bytes(4)
    mantissa, exponent = math.frexp(top)
    scale = 256 * mantissa / top
    return bytes([min(255, int(c * scale)) for c in p] + [exponent + 128])


def irradiance(pixels, w, h):
    coeff = [[0.0] * 3 for _ in range(9)]
    stride = 4
    da = 2 * math.pi * stride / w * math.pi * stride / h
    for y in range(stride // 2, h, stride):
        theta = math.pi * (y + .5) / h
        s, ny = math.sin(theta), math.cos(theta)
        for x in range(stride // 2, w, stride):
            phi = (x / w - .5) * 2 * math.pi
            nx, nz = s * math.sin(phi), s * math.cos(phi)
            basis = (.282095, .488603*ny, .488603*nz, .488603*nx,
                     1.092548*nx*ny, 1.092548*ny*nz, .315392*(3*nz*nz-1),
                     1.092548*nx*nz, .546274*(nx*nx-ny*ny))
            for i, factor in enumerate(basis):
                weight = factor * s * da
                for c, value in enumerate(pixels[y*w+x]):
                    coeff[i][c] += value * weight
    # Cosine-convolved radiance divided by pi, for Lambertian diffuse response.
    return [value * (1 if i == 0 else 2/3 if i <= 3 else 1/4)
            for i, rgb in enumerate(coeff) for value in rgb]


def convert(source, destination, preview):
    w, h = 2048, 1024
    pixels = list(map(linear, read(source, w, h)))
    for y in range(h):
        for x in range(w):
            i = y*w+x
            # The engine supplies its own directional sun. Exclude the photographed
            # point source from indirect light, while retaining the nearby sky.
            px = pixels[i]
            # Neutral daylight grade in linear light. Retain luminance structure
            # while removing the warm low-sun cast of the field panorama.
            lum = max(.0001, sum(v*k for v,k in zip(px, (.2126,.7152,.0722))))
            value = min(3.0, lum ** 1.15) * 1.1
            pixels[i] = tuple(value * (.38 + .62 * v / lum) * gain
                              for v, gain in zip(px, (.88, .98, 1.13)))
    lighting = irradiance(pixels, w, h)
    with destination.open("wb") as out:
        while w >= 16:
            out.write(b"".join(map(encode, pixels)))
            if w == 2048:
                # Thumbnail has the same image orientation as the input panorama.
                def display(c):
                    return int(255 * (max(0, c) / (1 + max(0, c))) ** (1 / 2.2))
                thumb = bytes(c for y in range(0, h, 4) for x in range(0, w, 4)
                              for c in (*map(display, reversed(pixels[y*w+x])), 255))
                preview.write_bytes(struct.pack("<2sIHHI",b"BM",54+len(thumb),0,0,54)
                    +struct.pack("<IiiHHIIiiII",40,w//4,-h//4,1,32,0,len(thumb),0,0,0,0)+thumb)
            pixels = [tuple(sum(pixels[(2*y+dy)*w+2*x+dx][k] for dy in (0,1) for dx in (0,1))*0.25
                            for k in range(3)) for y in range(h//2) for x in range(w//2)]
            w, h = w//2, h//2
        out.write(struct.pack("<27f", *lighting))


if __name__ == "__main__":
    convert(*(Path(arg) for arg in sys.argv[1:]))
