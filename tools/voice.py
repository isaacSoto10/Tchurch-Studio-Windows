# SPDX-License-Identifier: GPL-2.0-or-later
"""Package only the native Vosk runtime, Spanish acoustic model and original notices."""
from pathlib import Path
from zipfile import ZipFile
import hashlib
import shutil
import sys
import urllib.request
import time

root = Path(__file__).resolve().parents[1]
cache = root / 'cache'
target = Path(sys.argv[1]).resolve()
cache.mkdir(exist_ok=True)
target.mkdir(parents=True, exist_ok=True)

def archive(name, url, digest):
    path = cache / name
    for retry in range(3):
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            try:
                with urllib.request.urlopen(url, timeout=90) as incoming, path.open('wb') as output:
                    shutil.copyfileobj(incoming, output)
            except OSError:
                if retry == 2:
                    raise
                time.sleep(2)
                continue
        if hashlib.sha256(path.read_bytes()).hexdigest() == digest:
            return ZipFile(path)
    raise RuntimeError('No se pudo verificar el paquete '+name)

with archive('vosk.zip',
             'https://files.pythonhosted.org/packages/c0/4c/deb0861f7da9696f8a255f1731bb73e9412cca29c4b3888a3fcb2a930a59/vosk-0.3.45-py3-none-win_amd64.whl',
             '6994ddc68556c7e5730c3b6f6bad13320e3519b13ce3ed2aa25a86724e7c10ac') as z:
    for name in ('libgcc_s_seh-1.dll','libstdc++-6.dll','libvosk.dll','libwinpthread-1.dll'):
        (target / name).write_bytes(z.read('vosk/'+name))

base = target / 'es'
with archive('spanish.zip','https://alphacephei.com/vosk/models/vosk-model-small-es-0.42.zip',
             '09b239888f633ef2f0b4e09736e3d9936acfd810bc65d53fad45261762c6511f') as z:
    for item in z.infolist():
        if item.is_dir():
            continue
        prefix = 'vosk-model-small-es-0.42/'
        assert item.filename.startswith(prefix)
        dest = (base/item.filename[len(prefix):]).resolve()
        dest.relative_to(base)
        dest.parent.mkdir(exist_ok=True, parents=True)
        dest.write_bytes(z.read(item))
