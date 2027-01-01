#!/usr/bin/env python3
"""Packs the committed source and the built patch into build/Kenwouldnt-<version>.zip: unpack it and run install.py.

  package.py build/kenwouldnt.patch        (developers: make package)

Not for publication: the patch holds the compiled codecs. Kenwood's firmware is not in it.
"""
import re
import subprocess
import sys
import zipfile
from pathlib import Path

import kenwouldnt_patch

ROOT = Path(__file__).resolve().parent.parent


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    patch = Path(sys.argv[1]).resolve()
    version = kenwouldnt_patch.read(patch)[0]["version"]
    if not re.fullmatch(r"[\w.-]+", version):
        raise SystemExit(f"odd version in the patch: {version!r}")

    def git(*a):
        return subprocess.run(["git", "-C", str(ROOT), *a], check=True, capture_output=True, text=True).stdout
    if git("status", "--porcelain", "--untracked-files=no"):
        raise SystemExit("There are changes that are not committed: the package would not hold what was built.")
    src = re.search(r"^VERSION \?= (\S+)", git("show", "HEAD:src/arm/Makefile"), re.M)[1]
    if src != version:                      # install.py would refuse the package
        raise SystemExit(f"The patch is {version}, but the committed source code is {src}.")
    name = f"Kenwouldnt-{version}"
    out = ROOT / "build" / f"{name}.zip"
    out.unlink(missing_ok=True)
    git("archive", "--format=zip", f"--prefix={name}/", "-o", str(out), "HEAD")
    with zipfile.ZipFile(out, "a", zipfile.ZIP_DEFLATED) as z:
        z.write(patch, f"{name}/build/kenwouldnt.patch")
    print(f"{out}: {version}, commit {git('rev-parse', '--short', 'HEAD').strip()}")


if __name__ == "__main__":
    main()
