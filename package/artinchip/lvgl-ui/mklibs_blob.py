#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
#
# Build the shared-library blob loaded by the SPL into reserved RAM for the
# fast-boot demo (see kernel.its / lvgl-fast-init.c).
#
# Format: "AICL" + u32 lz4_len + u32 raw_len + u32 reserved, followed by the
# LZ4 legacy frame of a newc cpio archive.  The archive stores the libraries
# under their SONAME paths inside /usr/local/lib; the init unpacks them into
# a tmpfs mounted there.

import os
import struct
import subprocess
import sys
import tempfile

LIBS = [
    ("liblvgl.so.9", "usr/local/lib/liblvgl.so.9"),
    ("libmpp_base.so", "usr/local/lib/libmpp_base.so"),
    ("libartvg.so", "usr/local/lib/libartvg.so"),
    ("libmpp_decoder.so", "usr/local/lib/libmpp_decoder.so"),
    ("libmpp_disp.so", "usr/local/lib/libmpp_disp.so"),
    ("libmpp_ge.so", "usr/local/lib/libmpp_ge.so"),
    ("libmpp_ve.so", "usr/local/lib/libmpp_ve.so"),
    ("libdrm.so.2", "usr/lib/libdrm.so.2"),
    ("liblwrb.so", "usr/lib/liblwrb.so"),
    ("libc.so.6", "lib/libc.so.6"),
    ("libm.so.6", "lib/libm.so.6"),
    ("libdl.so.2", "lib/libdl.so.2"),
    ("librt.so.1", "lib/librt.so.1"),
    ("libpthread.so.0", "lib/libpthread.so.0"),
    ("ld-linux-riscv64-lp64d.so.1", "lib/ld-linux-riscv64-lp64d.so.1"),
]

NAME_PREFIX = "usr/local/lib/"


def cpio_header(fields):
    return b"070701" + b"".join(b"%08X" % f for f in fields)


def write_cpio(entries, out):
    ino = 1
    for name, data in entries:
        name_b = name.encode() + b"\0"
        hdr = cpio_header((ino, 0o100755, 0, 0, 1, 0, len(data),
                           0, 0, 0, 0, len(name_b), 0))
        out.write(hdr)
        out.write(name_b)
        out.write(b"\0" * ((-(len(hdr) + len(name_b))) % 4))
        out.write(data)
        out.write(b"\0" * ((-len(data)) % 4))
        ino += 1

    name_b = b"TRAILER!!!\0"
    hdr = cpio_header((ino, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, len(name_b), 0))
    out.write(hdr)
    out.write(name_b)
    out.write(b"\0" * ((-(len(hdr) + len(name_b))) % 4))


def strip_elf(strip_cmd, data, name):
    """Return a stripped copy of one library.

    This runs from TARGET_FINALIZE_HOOKS, before Buildroot strips the
    target tree, so the libraries in TARGET_DIR still carry their debug
    symbols on the first build after a clean.  Stripping here keeps the
    blob (and kernel.itb) the same size on every build.
    """
    with tempfile.NamedTemporaryFile(prefix="mklibs-", suffix=".so",
                                     delete=False) as f:
        path = f.name
        f.write(data)

    try:
        subprocess.run([strip_cmd, path], check=True)
        with open(path, "rb") as f:
            return f.read()
    except (OSError, subprocess.CalledProcessError) as e:
        sys.exit("mklibs_blob: strip %s failed: %s" % (name, e))
    finally:
        os.unlink(path)


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit("usage: mklibs_blob.py <target-dir> <output-blob> [strip-cmd]")

    target, output = sys.argv[1], sys.argv[2]
    strip_cmd = sys.argv[3] if len(sys.argv) == 4 else None
    entries = []

    for name, rel in LIBS:
        path = os.path.realpath(os.path.join(target, rel))
        if not os.path.exists(path):
            sys.exit("mklibs_blob: missing %s" % rel)
        with open(path, "rb") as f:
            data = f.read()
        if strip_cmd:
            data = strip_elf(strip_cmd, data, name)
        entries.append((NAME_PREFIX + name, data))

    cpio = os.path.join(os.path.dirname(output) or ".", ".libs.cpio")
    with open(cpio, "wb") as f:
        write_cpio(entries, f)

    try:
        with open(cpio, "rb") as f:
            raw = f.read()
        comp = subprocess.run(["lz4", "-l", "-1", "-c"],
                              input=raw, stdout=subprocess.PIPE,
                              check=True).stdout
    finally:
        os.unlink(cpio)

    with open(output, "wb") as f:
        f.write(b"AICL")
        f.write(struct.pack("<III", len(comp), len(raw), 0))
        f.write(comp)

    print("mklibs_blob: %u bytes raw, %u bytes lz4 -> %s"
          % (len(raw), len(comp), output))


if __name__ == "__main__":
    main()
