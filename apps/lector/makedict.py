#!/usr/bin/env python3
# Genera diccionario compacto desde dump de Wikcionario
# Uso: python makedict.py [entrada.xml.bz2] [salida.dic]

import sys, bz2, re, struct, os

if len(sys.argv) < 3:
    print("Uso: python makedict.py entrada.xml.bz2 salida.dic")
    sys.exit(1)

IN_FILE = sys.argv[1]
OUT_FILE = sys.argv[2]
LANG = sys.argv[3] if len(sys.argv) > 3 else None   # ej: es, en, fr
print(f"Idioma: {LANG or 'todos'}")

# Patrón para definiciones en Wikcionario: ;1 ..., ;2 ..., etc.
# También busca === {{sustantivo ...}} como encabezado
DEF_LINE_RE = re.compile(r'^;(\d+)\s*[:\s](.+)$', re.MULTILINE)
# Limpieza de wikitexto
LINK_RE = re.compile(r'\[\[([^\]|]+)\|([^\]]+)\]\]')          # [[enlace|texto]] -> texto
LINK2_RE = re.compile(r'\[\[([^\]]+)\]\]')                    # [[enlace]] -> enlace
TEMPLATE_RE = re.compile(r'\{\{[^}]+\}\}')                     # {{plantilla}} -> ""
BOLD_RE = re.compile(r"'''(.*?)'''")                          # '''texto''' -> texto
ITALIC_RE = re.compile(r"''(.*?)''")                          # ''texto'' -> texto
HTML_BR_RE = re.compile(r'<br\s*/?>', re.IGNORECASE)          # <br> -> espacio
HTML_ENT_RE = re.compile(r'&([a-z]+|#[0-9]+);')
ENT_MAP = {'lt': '<', 'gt': '>', 'quot': '"', 'amp': '&', 'nbsp': ' ', 'apos': "'"}
TAG_RE = re.compile(r'<[^>]*>')                               # <ref>, <sub>, <br>, etc.

def clean_def(text):
    """Limpia wikitexto a texto plano"""
    text = LINK_RE.sub(r'\2', text)      # [[link|texto]] -> texto
    text = LINK2_RE.sub(r'\1', text)      # [[link]] -> link
    # plantillas de una palabra: {{plm|libro}} -> libro ( sino se pierde la definicion corta)
    text = re.sub(r'\{\{(?:plm|l\+|trad|traducci[oó]n)\|([^|}]+)\}\}', r'\1', text, flags=re.IGNORECASE)
    text = TEMPLATE_RE.sub('', text)      # {{...}} -> ""
    text = BOLD_RE.sub(r'\1', text)       # '''x''' -> x
    text = ITALIC_RE.sub(r'\1', text)     # ''x'' -> x
    text = HTML_ENT_RE.sub(lambda m: ENT_MAP.get(m.group(1), ' '), text)  # &lt; -> <
    text = TAG_RE.sub(' ', text)          # quita <ref>, <sub>, <br> y su contenido de etiqueta
    text = re.sub(r'\s+', ' ', text).strip()  # normalizar espacios
    text = text.strip('.,;: ')            # limpiar puntuacion sobrante al inicio/fin
    return text

def isolate_language(text, lang):
    """Aísla solo la seccion == {{lengua|XX}} == de una pagina"""
    pat = r'^==\s*\{\{lengua\|' + re.escape(lang) + r'\}\}\s*==\s*$'
    m = re.search(pat, text, re.MULTILINE | re.IGNORECASE)
    if not m:
        return ''
    start = m.end()
    # terminar solo en otra seccion de idioma, no en secciones gramaticales
    m2 = re.search(r'^==\s*\{\{lengua\|[^}]+\}\}\s*==\s*$', text[start:], re.MULTILINE | re.IGNORECASE)
    end = start + m2.start() if m2 else len(text)
    return text[start:end]

def extract_defs(text):
    """Extrae definiciones del wikitexto"""
    defs = []
    # Buscar líneas ;1 ..., ;2 ..., etc.
    for m in DEF_LINE_RE.finditer(text):
        d = m.group(2).strip()
        d = clean_def(d)
        if len(d) > 3 and len(d) < 500:
            defs.append(d)
    return defs[:5]  # máximo 5 definiciones

def main():
    print(f"Procesando {IN_FILE}...")
    entries = {}
    count = 0

    with bz2.open(IN_FILE, 'rt', encoding='utf-8') as f:
        page = {'title': '', 'text': ''}
        in_text = False
        text_parts = []

        for line in f:
            line = line.rstrip('\n')
            if '<page>' in line:
                page = {'title': '', 'text': ''}
                in_text = False
                text_parts = []
            elif '</page>' in line:
                if page['title'] and page['text']:
                    title = page['title'].strip()
                    # Solo entradas principales
                    if (':' not in title and '/' not in title and
                        not title.startswith('Wikcionario:') and
                        not title.startswith('Plantilla:') and
                        not title.startswith('Categoría:') and
                        not title.startswith('Módulo:') and
                        not title.startswith('Ayuda:') and
                        len(title) < 50):
                        txt = isolate_language(page['text'], LANG) if LANG else page['text']
                        defs = extract_defs(txt)
                        if defs:
                            key = title.lower()
                            # Dos paginas pueden llamarse igual (guerra / Guerra):
                            # conservar siempre la definicion mas larga, no la ultima
                            if key in entries:
                                oldlen = sum(len(x) for x in entries[key])
                                newlen = sum(len(x) for x in defs)
                                if newlen <= oldlen:
                                    continue
                            entries[key] = defs
                            count += 1
                            if count % 1000 == 0:
                                print(f"  {count} entradas...")
            elif '<title>' in line and '</title>' in line:
                page['title'] = line.split('<title>')[1].split('</title>')[0]
            elif '<text' in line:
                in_text = True
                if '</text>' in line:
                    page['text'] = line.split('>', 1)[1].split('</text>')[0]
                    in_text = False
                else:
                    text_parts = [line.split('>', 1)[1] if '>' in line else '']
            elif '</text>' in line:
                text_parts.append(line.split('</text>')[0])
                page['text'] = '\n'.join(text_parts)
                in_text = False
            elif in_text:
                text_parts.append(line)

    print(f"Total: {count} palabras con definiciones")

    # Escribir formato binario compacto
    sorted_words = sorted(entries.keys())

    with open(OUT_FILE, 'wb') as out:
        out.write(struct.pack('<I', len(sorted_words)))

        offset_pos = out.tell()
        out.write(b'\x00' * (4 * len(sorted_words)))

        offsets = []
        for w in sorted_words:
            offsets.append(out.tell())
            defs = entries[w]
            out.write(w.encode('utf-8') + b'\x00')
            for d in defs:
                out.write(d.encode('utf-8') + b'\x00')
            out.write(b'\x00')  # fin de definiciones

        out.seek(offset_pos)
        for off in offsets:
            out.write(struct.pack('<I', off))

    print(f"Diccionario guardado en {OUT_FILE} ({os.path.getsize(OUT_FILE)/1024/1024:.1f} MB)")

if __name__ == '__main__':
    main()