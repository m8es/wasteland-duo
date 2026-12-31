#!/usr/bin/env python3
"""Gets the large Fallout 2 mods ready for the phone.

    prepare_mods.py DOWNLOADS FALLOUT2 OUT [mod ...]

DOWNLOADS holds the makers' own downloads, FALLOUT2 is the installed game.
Each mod becomes a folder in OUT with only what the phone's engine reads. The
two archives they share with Fallout 2 are stored once, beside them. Thousands
of small files are packed into one archive, which copies much faster.
"""
import multiprocessing
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

SKIP = {"exe", "dll", "pdf", "scr", "bat", "ico", "png", "url", "lnk", "md", "db", "ds_store", "rtf", "html"}


def squeeze(job):
    path, _ = job
    with open(path, "rb") as f:
        data = f.read()
    packed = zlib.compress(data, 6)
    return (packed, len(data), 1) if len(packed) < len(data) * 0.95 else (data, len(data), 0)


def pack(folder, out, leave=lambda rel: False):
    """A folder as an archive of Fallout 2's kind. Returns what it left out."""
    jobs, left = [], []
    for root, _, names in os.walk(folder):
        for name in names:
            path = os.path.join(root, name)
            rel = os.path.relpath(path, folder).replace(os.sep, "\\")
            (left if leave(rel.lower()) else jobs).append((path, rel))
    # The engine looks names up by halving, without regard to case.
    jobs.sort(key=lambda j: j[1].lower())
    tree, at = [struct.pack("<I", len(jobs))], 0
    with open(out, "wb") as f, multiprocessing.Pool() as pool:
        for (path, rel), (data, size, small) in zip(jobs, pool.imap(squeeze, jobs, 64)):
            f.write(data)
            name = rel.encode("latin-1", "replace")
            tree.append(struct.pack("<I", len(name)) + name + struct.pack("<BIII", small, size, len(data), at))
            at += len(data)
        tree = b"".join(tree)
        f.write(tree + struct.pack("<II", len(tree), at + len(tree) + 8))
    print(f"  {os.path.basename(out)}: {len(jobs)} files, {os.path.getsize(out) >> 20} MB", flush=True)
    return left


def child(folder, name):
    for each in os.listdir(folder):
        if each.lower() == name.lower():
            return os.path.join(folder, each)
    return None


def merge(source, target):
    """Copies a folder over another one, whatever the case of the names."""
    os.makedirs(target, exist_ok=True)
    have = {n.lower(): n for n in os.listdir(target)}
    for name in os.listdir(source):
        if name.lower().rsplit(".", 1)[-1] in SKIP:
            continue
        a, b = os.path.join(source, name), os.path.join(target, have.get(name.lower(), name))
        if os.path.isdir(a):
            merge(a, b)
        else:
            if os.path.exists(b):
                os.remove(b)
            shutil.copyfile(a, b)


def take(source, target, names):
    os.makedirs(target, exist_ok=True)
    for name in names:
        path = child(source, name)
        if path is None:
            print("  not there:", name)
        elif os.path.isdir(path):
            merge(path, child(target, name) or os.path.join(target, name))
        else:
            old = child(target, name)
            if old:
                os.remove(old)
            shutil.copyfile(path, os.path.join(target, name))


def config(target, own_archives=False, more=""):
    up = "" if own_archives else "..\\"
    with open(os.path.join(target, "mod.cfg"), "w", newline="") as f:
        f.write(f"[system]\r\nmaster_dat={up}master.dat\r\ncritter_dat={up}critter.dat\r\n{more}")


def music(fallout2, target):
    """Fallout 2's own tracks, where the mod has none of that name."""
    for way in ("data/sound/music", "sound/music"):
        folder = fallout2
        for part in way.split("/"):
            folder = folder and child(folder, part)
        if not folder:
            continue
        there = target
        for part in ("data", "sound", "music"):
            there = child(there, part) or os.path.join(there, part)
            os.makedirs(there, exist_ok=True)
        have = {n.lower().rsplit(".", 1)[0] for n in os.listdir(there)}
        for name in os.listdir(folder):
            if name.lower().endswith(".acm") and name.lower()[:-4] not in have:
                shutil.copyfile(os.path.join(folder, name), os.path.join(there, name))
        return


def inno(downloads, word, work, *more):
    files = [n for n in os.listdir(downloads) if word in n.lower() and n.lower().endswith(".exe")]
    subprocess.run([os.environ.get("INNOEXTRACT", "innoextract"), "-s", "-m", "-d", work, *more, os.path.join(downloads, files[0])], check=True)
    return work


def unzip(downloads, word, work, wanted=lambda n: True):
    files = [n for n in os.listdir(downloads) if any(w in n.lower() for w in word) and n.lower().endswith(".zip")]
    with zipfile.ZipFile(os.path.join(downloads, files[0])) as z:
        names = [n for n in z.namelist() if "__MACOSX" not in n and n.lower().rsplit(".", 1)[-1] not in SKIP and wanted(n)]
        z.extractall(work, names)
    return os.path.join(work, names[0].split("/")[0])


def resurrection(d, f2, work, out):
    base = os.path.join(inno(d, "fores", work), "app")
    mod = os.path.join(base, "Resurrection")
    take(mod, out, ["data", "fores.dat", "fores_critter.dat", "ddraw.ini", "CriticalOverrides.ini", "party_op.ini"])
    merge(os.path.join(base, "sound", "music"), os.path.join(out, "data", "sound", "music"))
    music(f2, out)
    config(out, more="critter_patches=fores_critter.dat\r\n")


def nevada(d, f2, work, out):
    base = inno(d, "nevada", work)
    names = ["DATA", "MODS", "Patch000.dat", "Patch001.dat", "f2_res.dat", "sfall.dat", "ddraw.ini", "sfall-mods.ini", "translations.ini", "AmmoNevada.ini"]
    take(os.path.join(base, "app"), out, names)
    for root, folders, _ in os.walk(base):
        if os.path.basename(root) == "Components" and "ENG" in folders:
            english = os.path.join(root, "ENG")
            take(english, out, [n for n in os.listdir(english) if n.lower() in {x.lower() for x in names}])
    music(f2, out)
    config(out)


def sonora(d, f2, work, out):
    base = unzip(d, ("sonora",), work, lambda n: "fallout-sonora" not in n and "mapper" not in n)
    take(base, out, ["data", "master.dat", "critter.dat", "fission.dat"])
    config(out, own_archives=True)


def olympus(d, f2, work, out):
    base = os.path.join(inno(d, "2207", work), "app")
    take(base, out, ["data", "SOUND", "MODS", "master.dat", "critter.dat", "patch000.dat", "f2_res.dat", "sfall.dat", "ddraw.ini", "sfall-mods.ini", "translations.ini", "party_op.ini", "perks.ini"])
    config(out, own_archives=True)


def yesterday(d, f2, work, out):
    base = unzip(d, ("fallouty", "yes.zip"), work, lambda n: "/_tools/" not in n and "/appearance/" not in n)
    take(base, out, ["data", "mods", "ddraw.ini", "sfall.dat"])
    shutil.copyfile(child(f2, "patch000.dat"), os.path.join(out, "patch000.dat"))
    pack(os.path.join(base, "f2_res.dat"), os.path.join(out, "f2_res.dat"))
    for name in ("patch001.dat", "patch002.dat"):
        pack(os.path.join(base, name), os.path.join(out, name))
    music(f2, out)
    config(out)


def mutants(d, f2, work, out):
    base = unzip(d, ("mutantsrising", "mrising"), work)
    take(base, out, ["data", "ddraw.ini", "sfall.dat", "f2_res.dat", "Books.ini", "Elevators.ini", "Perks.ini"])
    mods = os.path.join(out, "mods")
    os.makedirs(mods, exist_ok=True)
    shutil.copyfile(os.path.join(base, "mods", "sfall-mods.ini"), os.path.join(mods, "sfall-mods.ini"))
    for path, rel in pack(os.path.join(base, "mods", "mr"), os.path.join(mods, "mr.dat"), lambda n: n.startswith("sound\\music\\")):
        to = os.path.join(out, "data", *rel.lower().split("\\"))
        os.makedirs(os.path.dirname(to), exist_ok=True)
        shutil.copyfile(path, to)
    with open(os.path.join(mods, "mods_order.txt"), "w") as f:
        f.write("mr.dat\n")
    music(f2, out)
    config(out)


MODS = {"Resurrection": resurrection, "Nevada": nevada, "Sonora": sonora, "Olympus 2207": olympus, "Yesterday": yesterday, "Mutants Rising": mutants}


def main():
    downloads, fallout2, out = sys.argv[1:4]
    os.makedirs(out, exist_ok=True)
    for name in ("master.dat", "critter.dat"):
        if not os.path.exists(os.path.join(out, name)):
            shutil.copyfile(child(fallout2, name), os.path.join(out, name))
    for name in sys.argv[4:] or MODS:
        print(name, flush=True)
        target = os.path.join(out, name)
        if os.path.exists(target):
            print("  is there already")
            continue
        with tempfile.TemporaryDirectory(dir=os.environ.get("WORK")) as work:
            MODS[name](downloads, fallout2, work, target + ".part")
        os.rename(target + ".part", target)


if __name__ == "__main__":
    main()
