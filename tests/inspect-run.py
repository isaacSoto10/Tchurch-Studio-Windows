# SPDX-License-Identifier: GPL-2.0-or-later
"""Quick diagnostic on a disposable runner. No installers or packages are published by this task."""
from pathlib import Path
import os
import subprocess
import shutil
import json
import sys
from fixtures import make
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

if os.environ.get("GITHUB_ACTIONS") != "true" or os.environ.get("RUNNER_ENVIRONMENT") != "github-hosted":
    raise SystemExit("Se necesita un equipo efímero de GitHub.")
root = Path(__file__).resolve().parents[1]
evidence = root / "evidence"
bin_dir = root / "dist" / "bin" / "64bit"
work = Path(os.environ["RUNNER_TEMP"]) / "Prueba de medios"
profile = Path(os.environ["APPDATA"]) / "Tchurch Studio Broadcast" / "obs-studio"
if profile.exists() or work.exists():
    raise SystemExit("Este ensayo necesita una cuenta limpia.")
evidence.mkdir(exist_ok=True)
make(work)
os.environ["TCHURCH_CI_TEST"] = str(work)
ok = True
for page in (1,2):
    proc = subprocess.run([bin_dir/"PrepararMedio.exe",work/"paginas.pdf",evidence/f"pagina{page}.png","pdf",str(page)],
                          capture_output=True,timeout=30)
    print("PDF",page,proc.returncode,repr(proc.stdout[:300]),repr(proc.stderr[:300]),flush=True)
    try:
        obj=json.loads(proc.stdout)
        ok &= proc.returncode==0 and obj.get('pagina')==page and obj.get('paginas')==2
    except (ValueError,TypeError):
        ok = False
app = subprocess.Popen([bin_dir/"TchurchStudio.exe","--disable-shutdown-check","--verbose"],cwd=bin_dir)
try:
    code=app.wait(timeout=95)
    print("Aplicación",code)
    ok &= code==0
except subprocess.TimeoutExpired:
    print("Tiempo de espera agotado.")
    app.kill()
    app.wait()
    ok=False
finally:
    for p in work.glob("*.png"):
        if p.name!="foto.png":
            shutil.copy(p,evidence/p.name)
    checks=work/'checks.txt'
    if checks.exists():
        shutil.copy(checks,evidence/'checks.txt')
        result=checks.read_text(encoding='utf-8')
        print(result)
        sample=work/'ensayo.mkv'
        if sample.is_file():
            for mode,name,extras in [('av','grabacion',[]),('frame','encuadre',['200'])]:
                snapshot=subprocess.run([bin_dir/"PrepararMedio.exe",sample,evidence/f"{name}.png",mode,*extras],
                                        capture_output=True,timeout=30)
                print(mode, snapshot.returncode, repr(snapshot.stdout[:200]))
                ok &= snapshot.returncode==0 and bool(snapshot.stdout)
            vertical=work/"prueba-vertical.mp4"
            cut=subprocess.run([bin_dir/"PrepararMedio.exe",sample,vertical,"encode","0","1900","50"],
                               capture_output=True,timeout=90)
            print("MP4",cut.returncode,repr(cut.stderr[:300]))
            ok &= cut.returncode==0 and vertical.exists()
            if vertical.exists():
                shot=subprocess.run([bin_dir/"PrepararMedio.exe",vertical,evidence/"vertical.png","av"],
                                    capture_output=True,timeout=30)
                print("Revisar vertical",shot.returncode,repr(shot.stdout[:200]))
                ok &= shot.returncode==0 and b'"h":1280' in shot.stdout
        ok &= 'PASS Estudio operativo' in result
    else:
        ok=False
    for log in (profile/'logs').glob('*.txt'):
        lines=log.read_text(encoding='utf-8', errors='ignore').splitlines()
        for line in lines:
            if any(k in line for k in ('failed','Failed','error','Error','device','D3D11','recording','Output ','[obs-browser]','adapter','video settings')):
                print(line[:240])
raise SystemExit(0 if ok else 1)
