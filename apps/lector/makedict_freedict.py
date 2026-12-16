"""Convierte un diccionario FreeDict (.tei) al formato binario del lector.

Uso: python makedict_freedict.py entrada.tei salida.dic

Formato de salida (el mismo que lee lector.c):
  [n:4][offsets:4*n][palabra\\0def\\0def\\0\\0]...   ordenado por minusculas
"""
import sys, re, struct, os, html

ENTRY_RE = re.compile(r'<entry>(.*?)</entry>', re.S)
ORTH_RE = re.compile(r'<orth[^>]*>(.*?)</orth>', re.S)
QUOTE_RE = re.compile(r'<cit[^>]*type="trans"[^>]*xml:lang="es"[^>]*>(.*?)</cit>', re.S)
QD_RE = re.compile(r'<quote[^>]*>(.*?)</quote>', re.S)
TAG_RE = re.compile(r'<[^>]*>')

def limpiar(s):
    s = TAG_RE.sub('', s)
    s = html.unescape(s)
    return re.sub(r'\s+', ' ', s).strip()

def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return
    src, dst = sys.argv[1], sys.argv[2]
    txt = open(src, encoding='utf-8', errors='replace').read()
    print(f"archivo: {os.path.getsize(src)/1e6:.1f} MB")

    entries = {}
    for bloque in ENTRY_RE.finditer(txt):
        b = bloque.group(1)
        m = ORTH_RE.search(b)
        if not m:
            continue
        palabra = limpiar(m.group(1)).lower()
        if not palabra or len(palabra) > 60:
            continue
        defs = []
        for cit in QUOTE_RE.finditer(b):
            for q in QD_RE.finditer(cit.group(1)):
                d = limpiar(q.group(1))
                if d and d not in defs:
                    defs.append(d)
                if len(defs) >= 5:
                    break
            if len(defs) >= 5:
                break
        if not defs:
            continue
        # si la palabra ya existe, juntar definiciones sin repetir
        prev = entries.get(palabra, [])
        for d in defs:
            if d not in prev:
                prev.append(d)
        entries[palabra] = prev[:5]

    print(f"Total: {len(entries)} palabras con traduccion")
    palabras = sorted(entries.keys())
    with open(dst, 'wb') as out:
        out.write(struct.pack('<I', len(palabras)))
        pos = out.tell()
        out.write(b'\x00' * (4 * len(palabras)))
        offs = []
        for w in palabras:
            offs.append(out.tell())
            out.write(w.encode('utf-8') + b'\x00')
            for d in entries[w]:
                out.write(d.encode('utf-8') + b'\x00')
            out.write(b'\x00')
        out.seek(pos)
        for o in offs:
            out.write(struct.pack('<I', o))
    print(f"Guardado en {dst} ({os.path.getsize(dst)/1024/1024:.1f} MB)")

if __name__ == '__main__':
    main()
