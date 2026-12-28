# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""Read the roof and wall polygons out of a *-roof-graph.bin artifact.

Layout: steps/v7/v7-roof-graph-format.h (one RGRAPH blob per building).
"""
import struct

import numpy as np

from surface import Flat

PLANES, CORNERS, PATHS = 0x01, 0x06, 0x0B
KINDS = {0: "roof", 1: "roof", 2: "wall", 3: "ground"}   # rg_plane_type_t; 0 = unclassified
REJECTED = 0x0001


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


def read_flats(path):
    """All live roof and wall polygons of the artifact, as Flat objects."""
    out = []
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
        planes = {}
        for r in inline_items(section[PLANES]):
            pid, flags = struct.unpack_from("<IH", r, 0)
            if not flags & REJECTED:
                planes[pid] = KINDS[r[128]]
        corners = {struct.unpack_from("<I", r, 0)[0]: struct.unpack_from("<3d", r, 8)
                   for r in inline_items(section.get(CORNERS, b"\0" * 8))}
        for r in inline_items(section.get(PATHS, b"\0" * 8)):
            pid, n = struct.unpack_from("<II", r, 0)
            ids = struct.unpack_from(f"<{n}I", r, 8)
            if n >= 3 and planes.get(pid) in ("roof", "wall"):
                out.append(Flat(planes[pid], np.array([corners[i] for i in ids])))
    return out
