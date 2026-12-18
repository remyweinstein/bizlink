"""Check that the packaged Mach-O files can find their bundled dependencies."""
from pathlib import Path
import subprocess
import sys

app = Path(sys.argv[1]).resolve()
contents = app / "Contents"
executable_dir = contents / "MacOS"
frameworks = contents / "Frameworks"
if not (executable_dir / "BizLink").is_file():
    sys.exit(f"Missing BizLink executable in {app}")
if not (contents / "PlugIns/platforms/libqcocoa.dylib").is_file():
    sys.exit(f"Missing Qt Cocoa platform plugin in {app}")

system_prefixes = ("/usr/lib/", "/System/Library/")
framework_names = {path.stem for path in frameworks.glob("*.framework")}
errors = []

for binary in contents.rglob("*"):
    if binary.is_symlink() or not binary.is_file():
        continue
    if binary.suffix != ".dylib" and binary.name != "BizLink" and binary.name not in framework_names:
        continue
    name = binary.relative_to(app)
    dependencies = subprocess.check_output(["otool", "-L", binary], text=True)
    for line in dependencies.splitlines():
        if not line.startswith("\t"):
            continue
        dependency = line.strip().split(" (compatibility version", 1)[0]
        if dependency.startswith(system_prefixes):
            continue
        prefix, _, suffix = dependency.partition("/")
        root = {"@rpath": frameworks, "@executable_path": executable_dir,
                "@loader_path": binary.parent}.get(prefix)
        if root is None:
            errors.append(f"{name}: external dependency {dependency}")
            continue
        target = (root / suffix).resolve()
        if not target.is_relative_to(contents) or not target.is_file():
            errors.append(f"{name}: unresolved dependency {dependency}")

if errors:
    sys.exit("\n".join(errors))
