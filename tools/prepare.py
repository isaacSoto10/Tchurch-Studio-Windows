# SPDX-License-Identifier: GPL-2.0-or-later
"""Stage the source in a pinned checkout without reading any user profiles."""
from pathlib import Path
import shutil
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
engine = Path(sys.argv[1]).resolve()
if not (engine / "frontend/OBSApp.cpp").is_file():
    raise SystemExit("No se encontró el código del motor.")
patch = root / "patches/windows.patch"

def applicable(*args):
    result = subprocess.run(["git", "apply", "--check", *args, patch], cwd=engine,
                            stderr=subprocess.PIPE)
    return result.returncode == 0

if applicable():
    subprocess.run(["git", "apply", patch], cwd=engine, check=True)
elif not applicable("--reverse"):
    raise SystemExit("El motor tiene cambios incompatibles. Revisa el directorio .engine.")
target = engine / "frontend"
shutil.copytree(root / "src", target, dirs_exist_ok=True,
                ignore=shutil.ignore_patterns("*.user", ".DS_Store", "__pycache__"))
shutil.copyfile(root / "assets/Studio.ico", target / "tchurch-windows/Studio.ico")
shutil.copytree(root / "data", target / "tchurch-windows" / "data", dirs_exist_ok=True)
shutil.copyfile(root / "tests/StudioTest.cpp", target / "tchurch-windows/StudioTest.cpp")
shutil.copyfile(root / "tests/Commands.cpp", target / "tchurch-windows/Commands.cpp")
