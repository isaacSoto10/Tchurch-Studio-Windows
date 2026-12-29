# SPDX-License-Identifier: GPL-2.0-or-later
"""Convert the public-domain eBible spaRV1909 VPL edition to a compact, offline lookup."""
from pathlib import Path
from zipfile import ZipFile
import hashlib, json, re, sys

codes = 'GEN EXO LEV NUM DEU JOS JDG RUT 1SA 2SA 1KI 2KI 1CH 2CH EZR NEH EST JOB PSA PRO ECC SOL ISA JER LAM EZE DAN HOS JOE AMO OBA JON MIC NAH HAB ZEP HAG ZEC MAL MAT MAR LUK JOH ACT ROM 1CO 2CO GAL EPH PHI COL 1TH 2TH 1TI 2TI TIT PHM HEB JAM 1PE 2PE 1JO 2JO 3JO JUD REV'.split()
names = 'Génesis|Éxodo|Levítico|Números|Deuteronomio|Josué|Jueces|Rut|1 Samuel|2 Samuel|1 Reyes|2 Reyes|1 Crónicas|2 Crónicas|Esdras|Nehemías|Ester|Job|Salmos|Proverbios|Eclesiastés|Cantar de los Cantares|Isaías|Jeremías|Lamentaciones|Ezequiel|Daniel|Oseas|Joel|Amós|Abdías|Jonás|Miqueas|Nahúm|Habacuc|Sofonías|Hageo|Zacarías|Malaquías|Mateo|Marcos|Lucas|Juan|Hechos|Romanos|1 Corintios|2 Corintios|Gálatas|Efesios|Filipenses|Colosenses|1 Tesalonicenses|2 Tesalonicenses|1 Timoteo|2 Timoteo|Tito|Filemón|Hebreos|Santiago|1 Pedro|2 Pedro|1 Juan|2 Juan|3 Juan|Judas|Apocalipsis'.split('|')
short = 'Gn Ex Lv Nm Dt Jos Jue Rt 1S 2S 1R 2R 1Cr 2Cr Esd Neh Est Job Sal Pr Ec Cnt Is Jer Lm Ez Dn Os Jl Am Abd Jon Mi Nah Hab Sof Hag Zac Mal Mt Mr Lc Jn Hch Ro 1Co 2Co Ga Ef Flp Col 1Ts 2Ts 1Ti 2Ti Tit Flm Heb Stg 1Pe 2Pe 1Jn 2Jn 3Jn Jud Ap'.split()
assert len(codes) == len(names) == len(short) == 66

def build(zipped):
    with ZipFile(zipped) as z:
        raw = z.read('spaRV1909_vpl.txt')
    books = [dict(name=name, code=key, usfm=code) for name, key, code in zip(names, short, codes)]
    chapters = {}
    for line in raw.decode('utf-8-sig').splitlines():
        match = re.fullmatch(r'(\w+) (\d+):(\d+) ?(.*)', line)
        if not match:
            raise ValueError('Formato VPL inesperado')
        book, chapter, verse, text = match.groups()
        key = f'{codes.index(book)+1}/{int(chapter)}'
        verses = chapters.setdefault(key, [])
        if len(verses)+1 != int(verse):
            raise ValueError(f'Numeración inesperada en {key}')
        verses.append(text.strip())
    assert len(chapters) == 1189 and sum(map(len,chapters.values())) == 31102
    print('SHA256 VPL',hashlib.sha256(raw).hexdigest())
    target = Path(__file__).resolve().parents[1] / 'data' / 'RV1909.json'
    index = {'source': 'https://ebible.org/Bible/details.php?id=spaRV1909', 'license':'Public domain', 'books':books, 'chapters':chapters}
    target.write_text(json.dumps(index,ensure_ascii=False,separators=(',',':'))+'\n', encoding='utf-8')

if __name__ == '__main__':
    build(sys.argv[1])
