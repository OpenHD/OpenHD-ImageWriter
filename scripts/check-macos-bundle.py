"""Finish deploying and check the staged ARM64 bundle without executing it on the Intel host."""
from pathlib import Path
import os
import subprocess
import sys

app = Path(sys.argv[1])
opt = Path(os.environ["CMAKE_PREFIX_PATH"]).parent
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
    # The first entry of a dylib is its own install ID, not a dependency.
    dependencies = links.splitlines()[2 if path.suffix == ".dylib" else 1:]
    for line in dependencies:
        name = line.strip().split(" (compatibility")[0]
        if name.startswith(("/System/", "/usr/lib/")):
            continue
        # Qt 5 can copy a transitive dylib without changing its caller's load path.
        if name.startswith(str(opt) + "/") and name.endswith(".dylib"):
            bundled = "@executable_path/../Frameworks/" + Path(name).name
            subprocess.run(["install_name_tool", "-change", name, bundled, path], check=True)
            name = bundled
        target = Path(name.replace("@executable_path/", str(app / "Contents/MacOS") + "/")
                      .replace("@loader_path/", str(path.parent) + "/"))
        if not target.is_file() or app.resolve() not in target.resolve().parents:
            sys.exit(f"{path} still links to {name}")
