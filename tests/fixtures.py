# SPDX-License-Identifier: GPL-2.0-or-later
"""Deterministic local input. No webcam, microphone, account or connection required."""
from pathlib import Path
import wave
import struct
import zlib
import sys

def chunk(name, body):
    return struct.pack('>I', len(body)) + name + body + struct.pack('>I', zlib.crc32(name+body))

def make(folder):
    folder.mkdir(parents=True, exist_ok=True)
    # Large color areas make it possible to distinguish a successful recording from black frames.
    pixels = b''.join(b'\0' + bytes((112,76,230) if y < 48 else (32,166,157)) * 160 for y in range(90))
    (folder/'foto.png').write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB',160,90,8,2,0,0,0))
        + chunk(b'IDAT',zlib.compress(pixels)) + chunk(b'IEND',b''))
    with wave.open(str(folder/'audio.wav'),'wb') as f:
        f.setparams((1,2,16000,0,"NONE","not compressed"))
        f.writeframes(bytes(64000))
    objs = [b'<< /Type /Catalog /Pages 2 0 R >>', b'<< /Type /Pages /Count 2 /Kids [3 0 R 4 0 R] >>']
    for i in (5,6):
        objs.append(b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 800 450] /Resources << >> /Contents %d 0 R >>'%i)
    for color in (b'0.19 0.20 0.7', b'0.1 0.5 0.3'):
        stream = color+b' rg 0 0 800 450 re f\n'
        objs.append(b'<< /Length %d >>\nstream\n'%len(stream)+stream+b'endstream')
    pdf = b'%PDF-1.4\n'
    offsets = []
    for number, obj in enumerate(objs,1):
        offsets.append(len(pdf))
        pdf += b'%d 0 obj\n'%number+obj+b'\nendobj\n'
    index = len(pdf)
    pdf += b'xref\n0 7\n0000000000 65535 f \n'+b''.join(b'%010d 00000 n \n'%offset for offset in offsets)
    pdf += b'trailer\n<< /Size 7 /Root 1 0 R >>\nstartxref\n%d\n'%index+b'%%EOF\n'
    (folder/'paginas.pdf').write_bytes(pdf)
    (folder/'invalido.mp4').write_bytes(b'Not a media file')

if __name__ == '__main__':
    make(Path(sys.argv[1]))
