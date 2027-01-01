#!/usr/bin/env python3
"""mkgames.py FOLDER IMAGE START_SECTOR GIGABYTES

Makes the FAT32 file system for the GAMES partition with the content of FOLDER.
It has room for about 250 MB, but its allocation tables cover the given size, so
that gamespart can grow it on the device. Needs mkfs.vfat and mcopy."""
import os
import struct
import subprocess
import sys

CLUSTER = 8                 # sectors, 4 KB
CLUSTERS_NOW = 66000        # FAT32 needs at least 65525

folder, image, start = sys.argv[1], sys.argv[2], sys.argv[3]
CLUSTERS_MAX = int(sys.argv[4]) * 1024 ** 3 // 4096 - 100000
if os.path.exists(image):
    os.unlink(image)
with open(image, 'wb') as f:
    f.truncate(CLUSTERS_MAX * 4096)
subprocess.run(['mkfs.vfat', '-F', '32', '-s', str(CLUSTER), '-S', '512', '-n', 'GAMES', '-h', start, image],
               check=True, stdout=subprocess.DEVNULL)
subprocess.run(['mcopy', '-s', '-Q', '-i', image] + sorted(os.path.join(folder, n) for n in os.listdir(folder)) + ['::'], check=True)
with open(image, 'r+b') as f:
    boot = bytearray(f.read(512))
    reserved, fats = struct.unpack_from('<HB', boot, 14)
    old, = struct.unpack_from('<I', boot, 32)
    fat, = struct.unpack_from('<I', boot, 36)
    infosec, backup = struct.unpack_from('<HH', boot, 48)
    data = reserved + fats * fat
    total = data + CLUSTERS_NOW * CLUSTER
    boot[3:11] = b'RETROPOD'
    struct.pack_into('<I', boot, 32, total)
    for sector in (0, backup):
        f.seek(sector * 512)
        f.write(boot)
    f.seek(infosec * 512)
    info = bytearray(f.read(512))
    free, = struct.unpack_from('<I', info, 488)
    struct.pack_into('<I', info, 488, free - ((old - data) // CLUSTER - CLUSTERS_NOW))
    f.seek(infosec * 512)
    f.write(info)
    f.truncate(total * 512)
print(total)
