# SPDX-License-Identifier: GPL-2.0-or-later
"""Create an archive of the tracked Windows project and its pinned OBS source, without repositories or caches."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import argparse
import subprocess

root=Path(__file__).resolve().parents[1]
pins={
    "": "ba2f32bdf791005443988a4955e963663e16b1ed",
    "deps/libdshowcapture/src": "8878638324393815512f802640b0d5ce940161f1",
    "deps/libdshowcapture/src/external/capture-device-support": "fe9630974d47f51bf54826e72fb8b654e620aa93",
    "plugins/obs-browser": "3f0a2cdf378939ebe3c6f9ab36d4ea100c25aac2",
    "plugins/obs-websocket": "1ef34bf48110c2a18184e50e41cd0b1a855e2147",
}

def git(path,*args):
    return subprocess.check_output(["git","-C",str(path),*args])

def source(out,base,folder,rev,engine=False):
    # Read exact Git objects. This also keeps portable line endings and excludes every untracked file.
    from io import BytesIO
    archive=git(base,"archive","--format=zip",rev)
    with ZipFile(BytesIO(archive)) as z:
        for item in z.infolist():
            path=Path(item.filename)
            if item.is_dir() or ".git" in path.parts or ".." in path.parts or path.is_absolute():
                continue
            if engine and (".github" in path.parts or (item.external_attr>>16)&0o170000==0o120000):
                # Upstream CI signing helpers and Unix formatting links are not part of the Windows build.
                continue
            outfile="Tchurch-Studio-Windows/"+(folder/path).as_posix()
            out.writestr(outfile,z.read(item))

def build(dest,engine,ref):
    commit=git(root,'rev-parse',ref+'^{commit}').decode().strip()
    for folder,pin in pins.items():
        if git(engine/folder,"rev-parse","HEAD").decode().strip()!=pin:
            raise ValueError("Unexpected engine revision in "+folder)
    with ZipFile(dest,'x',compression=ZIP_DEFLATED,compresslevel=6) as out:
        source(out,root,Path(),commit)
        for folder,pin in pins.items():
            source(out,engine/folder,Path('obs-studio')/folder,pin,True)
        out.writestr("Tchurch-Studio-Windows/VERSION.txt",commit+"\n")
        out.writestr("Tchurch-Studio-Windows/obs-studio/REVISIONS.txt",
                    ''.join(pin+"  "+(folder or "obs-studio")+"\n" for folder,pin in pins.items()))
    with ZipFile(dest) as z:
        if len(z.namelist())!=len(set(z.namelist())) or z.testzip() is not None:
            raise ValueError("Source archive verification failed")
        print(f"{commit} · {len(z.namelist())} archivos · {dest.stat().st_size} bytes")

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("dest",type=Path)
    p.add_argument("--engine",type=Path,default=root/".engine")
    p.add_argument("--ref",default="HEAD")
    a=p.parse_args()
    build(a.dest,a.engine,a.ref)
