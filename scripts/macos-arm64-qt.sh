#!/bin/bash
# Keep the host Qt generators executable on Intel, but link and deploy ARM64.
set -euo pipefail
host="$(dirname "$(command -v qmake)")"
root="$(mktemp -d /tmp/qt.XXXXXXXX)"
export HOMEBREW_CACHE="$root/cache"
brew fetch --deps --os=sequoia --arch=arm qt@5
mkdir "$root/opt"
for bottle in "$HOMEBREW_CACHE"/downloads/*--*.bottle*.tar.gz; do
    tar -xf "$bottle" -C "$root/opt"
done
for formula in "$root"/opt/*; do
    mv "$formula" "$formula.cellar"
    ln -s "$formula.cellar"/* "$formula"
done

# Homebrew normally relocates these install names when pouring a bottle.
# Only visit real Mach-O libraries, including QML and platform plugins.
python3 - "$root" <<'PY'
from pathlib import Path
import re
import subprocess
import sys

root = Path(sys.argv[1])
for path in (root / "opt").rglob("*"):
    if path.is_symlink() or not path.is_file():
        continue
    with path.open("rb") as f:
        if f.read(4) != bytes.fromhex("cffaedfe"):
            continue
    args = []
    for i, line in enumerate(subprocess.check_output(["otool", "-L", path], text=True).splitlines()[1:]):
        name = line.strip().split(" (compatibility")[0]
        if name.startswith("@rpath/") and (path.parent / name[7:]).is_file():
            args.extend(["-change", name, str(path.parent / name[7:])])
        elif name.startswith("@@HOMEBREW_"):
            dest = name.replace("@@HOMEBREW_PREFIX@@", str(root))
            dest = re.sub(r"^@@HOMEBREW_CELLAR@@/([^/]+)/[^/]+/", rf"{root}/opt/\1/", dest)
            if not Path(dest).exists():
                sys.exit(f"Missing dependency {dest} of {path}")
            args.extend(["-id", dest] if i == 0 and Path(dest).samefile(path) else ["-change", name, dest])
    # Homebrew also leaves build-time search paths in some dylibs.
    if path.suffix == ".dylib":
        commands = subprocess.check_output(["otool", "-l", path], text=True)
        for rpath in re.findall(r"^ +path (@@HOMEBREW_.*) \(offset", commands, re.M):
            args.extend(["-delete_rpath", rpath])
    if args:
        subprocess.run(["install_name_tool", *args, path], check=True)
PY

qt="$root/opt/qt@5"
for tool in moc rcc uic qmake lrelease lupdate qmlimportscanner; do
    ln -sf "$host/$tool" "$qt/bin/$tool"
done
mkdir "$root/bin"
ln -s "$host/../lib" "$root/lib"
cp "$host/macdeployqt" "$root/bin/"
printf '[Paths]\nPrefix=%s\n' "$qt" > "$root/bin/qt.conf"
ln -sf "$root/bin/macdeployqt" "$qt/bin/macdeployqt"
{
    echo "CMAKE_PREFIX_PATH=$qt"
    echo "Qt5_DIR=$qt/lib/cmake/Qt5"
    echo "QML2_IMPORT_PATH=$qt/qml"
    echo "QT_PLUGIN_PATH=$qt/plugins"
} >> "$GITHUB_ENV"
echo "$root/bin" >> "$GITHUB_PATH"
