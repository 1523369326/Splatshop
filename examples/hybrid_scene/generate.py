"""Write three intersecting layers for the SplatEditor mixed-rendering example."""

import argparse
import math
from pathlib import Path
import struct


def write_ply(path, properties, vertex_struct, vertices):
    with path.open("wb") as stream:
        header = ["ply", "format binary_little_endian 1.0", f"element vertex {len(vertices)}"]
        header.extend(f"property {kind} {name}" for kind, name in properties)
        stream.write(("\n".join([*header, "end_header", ""])).encode("ascii"))
        for vertex in vertices:
            stream.write(vertex_struct.pack(*vertex))


def generate(directory):
    directory.mkdir(parents=True, exist_ok=True)
    xyz = [("float", axis) for axis in "xyz"]
    # The camera starts on the negative X side of this Z-up scene.
    gaussians = []
    for i in range(1400):
        z = 1 - 2 * (i + 0.5) / 1400
        angle = i * math.pi * (3 - math.sqrt(5))
        radius = math.sqrt(1 - z * z)
        x, y = radius * math.cos(angle), radius * math.sin(angle)
        light = 0.68 + 0.32 * max(0, (-x + z) / math.sqrt(2))
        dc = [(c * light - 0.5) / 0.28209479 for c in (1, 0.55, 0.12)]
        gaussians.append((0.65 * x, 0.72 + 0.65 * y, 1 + 0.65 * z,
                          *dc, 2.0, *([math.log(0.047)] * 3), 1, 0, 0, 0))
    attrs = ["f_dc_0", "f_dc_1", "f_dc_2", "opacity", "scale_0", "scale_1",
             "scale_2", "rot_0", "rot_1", "rot_2", "rot_3"]
    write_ply(directory / "amber-gaussians.ply", xyz + [("float", n) for n in attrs],
              struct.Struct("<14f"), gaussians)

    # An octahedron with flat-colored faces and independent OBJ vertex colors.
    ring = [(0.68 * math.cos(i * math.pi / 2), -0.68 + 0.68 * math.sin(i * math.pi / 2), 1)
            for i in range(4)]
    with (directory / "blue-mesh.obj").open("w", encoding="ascii") as stream:
        for i in range(8):
            a, b = ring[i % 4], ring[(i + 1) % 4]
            tip = (0, -0.68, 1.85 if i < 4 else 0.15)
            for x, y, z in ((a, b, tip) if i < 4 else (b, a, tip)):
                shade = 0.5 + 0.12 * (i % 4) + 0.12 * (i < 4)
                stream.write(f"v {x:.6f} {y:.6f} {z:.6f} 0.10 {0.56 * shade:.3f} {shade:.3f}\n")
            stream.write("f -3 -2 -1\n")

    # A tilted point-sampled torus passes in front of and behind both solids.
    points = []
    for i in range(240):
        t = math.tau * i / 240
        for j in range(16):
            u = math.tau * j / 16
            r = 1.18 + 0.092 * math.cos(u)
            x, y = r * math.sin(t), 1.23 * r * math.cos(t)
            z = 1 + 0.5 * x + 0.092 * math.sin(u)
            points.append((x, y, z, 115, 245, 160))
    write_ply(directory / "mint-points.ply", xyz + [("uchar", c) for c in ("red", "green", "blue")],
              struct.Struct("<3f3B"), points)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    generate(parser.parse_args().directory)
