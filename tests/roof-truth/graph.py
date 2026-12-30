# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Read the roof and wall polygons out of a *-roof-graph.bin artifact.

Layout: steps/v7/v7-roof-graph-format.h (one RGRAPH blob per building).
"""
import struct

import numpy as np

from surface import Flat

PLANES, CORNERS, PATHS, HOLES = 0x01, 0x06, 0x0B, 0x13
KINDS = {0: "roof", 1: "roof", 2: "wall", 3: "ground", 4: "other"}   # rg_plane_type_t; 0 = unclassified
REJECTED, OVERHANG = 0x0001, 0x0020


def inline_items(buf):
    """Items of an ARRAY_INLINE artifact."""
    n, stride = struct.unpack_from("<II", buf, 0)
    off = 8
    for _ in range(n):
        size = stride
        if stride == 0:
            size = struct.unpack_from("<I", buf, off)[0]
            off += 8
        yield buf[off:off + size]
        off += size if stride else (size + 7) & ~7


def sections(path):
    """{section type: bytes} for each building of the artifact."""
    for blob in inline_items(open(path, "rb").read()):
        if len(blob) < 32:
            continue
        if blob[:8] != b"RGRAPH\0\0":
            raise ValueError(f"{path}: not a roof graph")
        count = struct.unpack_from("<I", blob, 12)[0]
        section = {}
        for i in range(count):
            kind, _, off, size = struct.unpack_from("<IIQQ", blob, 32 + 24 * i)
            section[kind] = blob[off:off + size]
        yield section


def read_planes(path):
    """(flags, kind, normal, d) of every plane, live or not, with normal . p = d."""
    return [(struct.unpack_from("<H", r, 4)[0], KINDS[r[128]], np.array(struct.unpack_from("<3d", r, 32)),
             struct.unpack_from("<d", r, 56)[0]) for section in sections(path) for r in inline_items(section[PLANES])]


def read_flats(path):
    """All live polygons of the artifact (roofs, walls, floor), as Flat objects."""
    return [f for building in read_buildings(path) for f in building]


def read_buildings(path):
    """The same, as one list per building."""
    for section in sections(path):
        out = []
        planes = {}
        for r in inline_items(section[PLANES]):
            pid, flags = struct.unpack_from("<IH", r, 0)
            if not flags & REJECTED:
                planes[pid] = KINDS[r[128]], bool(flags & OVERHANG)
        corners = {struct.unpack_from("<I", r, 0)[0]: struct.unpack_from("<3d", r, 8)
                   for r in inline_items(section.get(CORNERS, b"\0" * 8))}
        rings = {PATHS: [], HOLES: []}
        for part, found in rings.items():
            for r in inline_items(section.get(part, b"\0" * 8)):
                pid, n = struct.unpack_from("<II", r, 0)
                if n >= 3 and pid in planes:
                    found.append((pid, np.array([corners[i] for i in struct.unpack_from(f"<{n}I", r, 8)])))
        for pid, outer in rings[PATHS]:
            kind, overhang = planes[pid]
            out.append(Flat(kind, outer, [h for p, h in rings[HOLES] if p == pid], overhang))
        yield out
