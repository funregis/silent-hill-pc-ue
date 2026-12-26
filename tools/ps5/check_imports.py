#!/usr/bin/env python3
"""Check that the console can resolve every function the PlayStation 5 binaries import.

The SDK's run-time linker stops a program at the first name it cannot find, with a line only the console's kernel log
shows. The SDK's stubs list what the console's modules export, so the check is made here: each strong import must come
from a module the file names (DT_NEEDED). "libkernel_web" is whichever of the console's three kernel libraries the
hosting process has loaded, so an import from it must be in all three.

  check_imports.py <sdk> <elf>...
"""

import os
import re
import subprocess
import sys

KERNELS = ("libkernel", "libkernel_sys", "libkernel_web")


def names(sdk, option, path):
    out = subprocess.run([os.path.join(sdk, "bin", "llvm-nm"), "-D", option, path], capture_output=True, text=True,
                         check=True).stdout
    # "w" and "v" are weak: the linker leaves them null.
    return {line.split()[-1].split("@")[0] for line in out.splitlines() if line.split()[-2] not in ("w", "v")}


def main(argv):
    if len(argv) < 3:
        sys.stderr.write(__doc__)
        return 2
    sdk = argv[1]
    exports = {name: names(sdk, "--defined-only", os.path.join(sdk, "target", "lib", name))
               for name in os.listdir(os.path.join(sdk, "target", "lib")) if re.fullmatch(r"lib(Sce|kernel)\w*\.so", name)}
    kernel = set.intersection(*(exports[name + ".so"] for name in KERNELS))
    failed = False
    for path in argv[2:]:
        dynamic = subprocess.run(["readelf", "-dW", path], capture_output=True, text=True, check=True).stdout
        needed = re.findall(r"\(NEEDED\).*\[(.*?)\.sprx\]", dynamic)
        available = set()
        for module in needed:
            available |= kernel if module in KERNELS else exports.get(module + ".so", set())
        imports = names(sdk, "--undefined-only", path)
        missing = sorted(imports - available)
        print(f"check_imports: {os.path.basename(path)}: {len(imports)} imports from {', '.join(needed)}")
        for name in missing:
            where = [module for module, defined in exports.items() if name in defined]
            print(f"check_imports: {os.path.basename(path)} imports {name}, which none of them exports"
                  f" (found in: {', '.join(where) or 'nothing'})", file=sys.stderr)
        failed |= bool(missing)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
