#!/usr/bin/env python3
"""The three mods that come as zip files, straight from the zip.

    mods_from_zips.py DOWNLOADS FALLOUT2 OUT MOD

Same result as prepare_mods.py, without unpacking gigabytes first. Can be
stopped and run again: it goes on where it was. Prints "ready" at the end.
"""
import multiprocessing
import os
import shutil
import struct
import sys
import zipfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import prepare_mods as mods

WORDS = {"Mutants Rising": ("mutantsrising", "mrising"), "Sonora": ("sonora",), "Yesterday": ("fallouty", "yes.zip")}
OPEN = {}


def squeeze(job):
    path, name = job
    if path not in OPEN:
        OPEN[path] = zipfile.ZipFile(path)
    data = OPEN[path].read(name)
    packed = zlib.compress(data, 6)
    return (packed, len(data), 1) if len(packed) < len(data) * 0.95 else (data, len(data), 0)


def pack(path, files, out):
    """files: (name in the zip, name in the archive)"""
    if os.path.exists(out):
        return
    files = sorted(files, key=lambda f: f[1].lower())
    tree, at = [struct.pack("<I", len(files))], 0
    with open(out + ".new", "wb") as f, multiprocessing.Pool() as pool:
        for (_, rel), (data, size, small) in zip(files, pool.imap(squeeze, [(path, n) for n, _ in files], 64)):
            f.write(data)
            name = rel.encode("latin-1", "replace")
            tree.append(struct.pack("<I", len(name)) + name + struct.pack("<BIII", small, size, len(data), at))
            at += len(data)
        tree = b"".join(tree)
        f.write(tree + struct.pack("<II", len(tree), at + len(tree) + 8))
    os.rename(out + ".new", out)
    print(" ", os.path.basename(out), len(files), "files", flush=True)


def main():
    downloads, fallout2, out, mod = sys.argv[1:5]
    found = [n for n in os.listdir(downloads) if n.lower().endswith(".zip") and any(w in n.lower() for w in WORDS[mod])]
    path = os.path.join(downloads, found[0])
    target = os.path.join(out, mod)
    if os.path.exists(target):
        return print("ready")
    part = target + ".part"
    z = zipfile.ZipFile(path)
    files = {}
    for i in z.infolist():
        if not i.is_dir() and "__MACOSX" not in i.filename and i.filename.lower().rsplit(".", 1)[-1] not in mods.SKIP:
            files[i.filename.split("/", 1)[1]] = i

    def under(folder):
        folder = folder.lower()
        return [(i.filename, n[len(folder):].replace("/", "\\")) for n, i in files.items() if n.lower().startswith(folder)]

    def put(i, name):
        folder, base = os.path.split(name)
        there = part
        for each in folder.split("/") if folder else []:
            there = mods.child(there, each) or os.path.join(there, each)
            os.makedirs(there, exist_ok=True)
        to = os.path.join(there, base)
        if os.path.exists(to) and os.path.getsize(to) == i.file_size:
            return
        with z.open(i) as a, open(to, "wb") as b:
            shutil.copyfileobj(a, b, 1 << 22)

    def take(*names):
        names = [n.lower() for n in names]
        for n, i in files.items():
            if n.split("/")[0].lower() in names:
                put(i, n)

    os.makedirs(part, exist_ok=True)
    if mod == "Sonora":
        take("data", "master.dat", "critter.dat", "fission.dat")
    elif mod == "Yesterday":
        pack(path, under("patch001.dat/"), os.path.join(part, "patch001.dat"))
        pack(path, under("patch002.dat/"), os.path.join(part, "patch002.dat"))
        pack(path, under("f2_res.dat/"), os.path.join(part, "f2_res.dat"))
        take("data", "mods", "ddraw.ini", "sfall.dat")
        shutil.copyfile(mods.child(fallout2, "patch000.dat"), os.path.join(part, "patch000.dat"))
    else:
        os.makedirs(os.path.join(part, "mods"), exist_ok=True)
        inside = under("mods/mr/")
        music = [f for f in inside if f[1].lower().startswith("sound\\music\\")]
        pack(path, [f for f in inside if f not in music], os.path.join(part, "mods", "mr.dat"))
        take("data", "ddraw.ini", "sfall.dat", "f2_res.dat", "Books.ini", "Elevators.ini", "Perks.ini")
        put(files["mods/sfall-mods.ini"], "mods/sfall-mods.ini")
        for name, rel in music:
            put(z.getinfo(name), "data/" + rel.lower().replace("\\", "/"))
        with open(os.path.join(part, "mods", "mods_order.txt"), "w") as f:
            f.write("mr.dat\n")
    if mod != "Sonora":
        mods.music(fallout2, part)
    mods.config(part, own_archives=mod == "Sonora")
    os.rename(part, target)
    print("ready")


if __name__ == "__main__":
    main()
