"""Fusiona dict_en.dic (FreeDict) con el SQLite en-es de WikDict 2_2026-11.

Uso: python makedict_wikdict.py dict_en.dic en-es.sqlite3 salida.dic
Las definiciones actuales van primero; las nuevas se agregan sin repetir (max 5).
"""
import sys, os, re, sqlite3, struct

def load_dic(path):
    entries = {}
    with open(path, 'rb') as f:
        n = struct.unpack('<I', f.read(4))[0]
        off = struct.unpack('<%dI' % n, f.read(4 * n))
        for o in off:
            f.seek(o)
            parts = []
            cur = b''
            while True:
                c = f.read(1)
                if c == b'\x00':
                    parts.append(cur.decode('utf-8', 'replace'))
                    cur = b''
                    if len(parts) >= 2 and parts[-1] == '':
                        break
                else:
                    cur += c
            word = parts[0]
            defs = [p for p in parts[1:] if p]
            if word:
                entries[word] = defs
    return entries

def write_dic(path, entries):
    words = sorted(entries.keys())
    with open(path, 'wb') as out:
        out.write(struct.pack('<I', len(words)))
        pos = out.tell()
        out.write(b'\x00' * (4 * len(words)))
        offs = []
        for w in words:
            offs.append(out.tell())
            out.write(w.encode('utf-8') + b'\x00')
            for d in entries[w][:5]:
                out.write(d.encode('utf-8') + b'\x00')
            out.write(b'\x00')
        out.seek(pos)
        for o in offs:
            out.write(struct.pack('<I', o))
    return len(words)

WORD_RE = re.compile(r"^[a-z][a-z'’\-]*$")

def clean(s):
    s = s.replace('\u200b', '')
    s = s.replace('\u2009', ' ')
    s = re.sub(r'\s+', ' ', s).strip()
    return s[:180]

def main():
    old_path, db_path, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
    entries = load_dic(old_path)
    print(f"actual: {len(entries)} palabras")
    db = sqlite3.connect(db_path)
    added_words = added_defs = used = skipped = 0
    for wrep, tlist in db.execute("SELECT written_rep, trans_list FROM simple_translation"):
        if not wrep or not tlist:
            skipped += 1
            continue
        w = wrep.strip().lower()
        if len(w) > 35 or not WORD_RE.match(w):
            skipped += 1
            continue
        senses = [clean(s) for s in tlist.split('|')]
        senses = [s for s in senses if s]
        if not senses:
            skipped += 1
            continue
        used += 1
        cur = entries.get(w)
        if cur is None:
            entries[w] = senses[:5]
            added_words += 1
            added_defs += len(entries[w])
        else:
            have = {d.lower()[:40] for d in cur}
            for s in senses:
                if len(cur) >= 5:
                    break
                if s.lower()[:40] not in have:
                    cur.append(s)
                    have.add(s.lower()[:40])
                    added_defs += 1
    total = write_dic(out_path, entries)
    print(f"sqlite usable: {used}  saltados: {skipped}")
    print(f"palabras nuevas: {added_words}  definiciones nuevas: {added_defs}")
    print(f"TOTAL: {total} palabras -> {out_path} ({os.path.getsize(out_path)/1024/1024:.1f} MB)")

if __name__ == '__main__':
    main()
