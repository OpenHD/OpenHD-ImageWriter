"""Check the staged ARM64 bundle without executing it on the Intel host."""
from pathlib import Path
import subprocess
import sys

app = Path(sys.argv[1])
for required in ("Frameworks/QtCore.framework/QtCore", "PlugIns/platforms/libqcocoa.dylib"):
    if not (app / "Contents" / required).is_file():
        sys.exit(f"Missing {required}")

for path in app.rglob("*"):
    if path.is_symlink() or not path.is_file():
        continue
    with path.open("rb") as f:
        if f.read(4) not in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xca\xfe\xba\xbf"):
            continue
    subprocess.run(["lipo", path, "-verify_arch", "arm64"], check=True)
    links = subprocess.check_output(["otool", "-arch", "arm64", "-L", path], text=True)
    for line in links.splitlines()[1:]:
        name = line.strip().split(" (compatibility")[0]
        if not name.startswith(("/System/", "/usr/lib/", "@rpath/", "@loader_path/", "@executable_path/")):
            sys.exit(f"{path} still links to {name}")
