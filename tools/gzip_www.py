# -*- coding: utf-8 -*-
"""
yoRadio webfajlok elokeszitese a fajlrendszer-kephez.

A yoRadio/www_work mappa (tomorites nelkuli, szerkesztheto forrasok) tartalmat gzip-pel
a yoRadio/data/www mappaba teszi, ahonnan a `pio run -t buildfs / uploadfs` keszit kepet.

Hasznalat
  * automatikusan: platformio.ini -> [env] -> extra_scripts = pre:tools/gzip_www.py
    (minden pio parancs elott lefut, de csak valtozas eseten ir)
  * kezzel:        python tools/gzip_www.py [-v]

Tulajdonsagok
  * csak akkor ir, ha a tartalom tenyleg valtozott (a regi .gz kicsomagolt tartalmat
    hasonlitja a forrassal) -> a git nem lat felesleges valtozast
  * reprodukalhato kimenet (nulla idobelyeg a gzip fejlecben): ugyanabbol a forrasbol
    mindig ugyanaz a bajtsor, barmelyik gepen
  * biztonsagos iras: ideiglenes fajlba ir, majd lecsereli, felbeszakadas nem hagy
    csonka .gz-t
  * kihagyja: mar tomoritett/binaris fajlokat (kepek, betutipusok, .gz), README.md-t,
    rejtett fajlokat, es onmagat; a NO_GZIP listaban levoket tomorites nelkul masolja
  * ha egy fajlnak van .gz valtozata, a mellette maradt tomoritetlen peldanyt torli
    a data/www-bol (kulonben a webszerver barmelyiket adhatja)
  * figyelmeztet, ha a data/www-ban van forras nelkuli fajl (nem torli)
"""
import argparse
import gzip
import io
import os
import sys
from pathlib import Path

SRC_DIR = Path("yoRadio") / "www_work"
DST_DIR = Path("yoRadio") / "data" / "www"

# Ezek a fajlnevek tomorites nelkul masolodnak (jelenleg nincs ilyen).
NO_GZIP = set()

# Nem tomorítjuk: mar tomoritett vagy binaris tipusok.
SKIP_EXTENSIONS = {
    ".gz", ".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".ico",
    ".woff", ".woff2", ".ttf", ".eot",
}
SKIP_NAMES = {"readme.md", "gzip_www.py", "gzip_to_data_www.py"}


def should_process(path):
    if not path.is_file():
        return False
    if path.name.startswith("."):
        return False
    if path.name.lower() in SKIP_NAMES:
        return False
    if path.suffix.lower() in SKIP_EXTENSIONS:
        return False
    return True


def gz_bytes(data):
    buf = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=buf, compresslevel=9, mtime=0) as gz:
        gz.write(data)
    return buf.getvalue()


def write_atomic(dst, payload):
    tmp = dst.with_name(dst.name + ".tmp")
    tmp.write_bytes(payload)
    os.replace(str(tmp), str(dst))


def gz_is_current(dst, data):
    try:
        return gzip.decompress(dst.read_bytes()) == data
    except (OSError, EOFError, gzip.BadGzipFile):
        return False


def sync_www(project_dir, verbose=False):
    src_dir = Path(project_dir) / SRC_DIR
    dst_dir = Path(project_dir) / DST_DIR
    if not src_dir.is_dir():
        print("[www] nincs %s mappa, kihagyva" % SRC_DIR)
        return 0
    dst_dir.mkdir(parents=True, exist_ok=True)

    changed = 0
    expected = set()

    for src in sorted(p for p in src_dir.iterdir() if should_process(p)):
        data = src.read_bytes()

        if src.name in NO_GZIP:
            expected.add(src.name)
            dst = dst_dir / src.name
            if dst.is_file() and dst.read_bytes() == data:
                if verbose:
                    print("[www] --  %s (valtozatlan)" % src.name)
                continue
            write_atomic(dst, data)
            print("[www] OK  %s (masolva)" % src.name)
            changed += 1
            continue

        gz_name = src.name + ".gz"
        expected.add(gz_name)

        stale = dst_dir / src.name              # tomoritetlen maradvany
        if stale.is_file():
            stale.unlink()
            print("[www] torolve: %s (maradt tomoritetlen peldany)" % src.name)
            changed += 1

        dst = dst_dir / gz_name
        if gz_is_current(dst, data):
            if verbose:
                print("[www] --  %s (valtozatlan)" % src.name)
            continue
        payload = gz_bytes(data)
        write_atomic(dst, payload)
        print("[www] OK  %s -> %s (%d -> %d bajt)" % (src.name, gz_name, len(data), len(payload)))
        changed += 1

    for dst in sorted(dst_dir.iterdir()):
        if dst.is_file() and not dst.name.startswith(".") and dst.name not in expected:
            print("[www] FIGYELEM: %s a data/www-ban van, de nincs forrasa a www_work-ben" % dst.name)

    if not changed:
        print("[www] a webfajlok naprakeszek")
    return changed


try:
    Import("env")  # PlatformIO / SCons alatt fut
    sync_www(env["PROJECT_DIR"])
except NameError:
    if __name__ == "__main__":  # onalloan: python tools/gzip_www.py
        ap = argparse.ArgumentParser(description="www_work -> data/www (gzip)")
        ap.add_argument("-v", "--verbose", action="store_true", help="a valtozatlan fajlokat is listazza")
        args = ap.parse_args()
        root = Path(__file__).resolve().parent.parent
        sync_www(root, args.verbose)
        sys.exit(0)
