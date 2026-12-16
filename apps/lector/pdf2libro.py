"""PDF -> TXT para SurfaceLector.

Uso:  python pdf2libro.py archivo.pdf
      python pdf2libro.py carpeta_con_pdfs
      python pdf2libro.py archivo.pdf salida.txt

Si el PDF es escaneado (fotos, sin texto) avisa: ese necesita OCR.
"""
import sys, os, re, glob

def limpiar(txt):
    txt = txt.replace('\r', '\n')
    txt = re.sub(r'[ \t]+', ' ', txt)
    txt = re.sub(r'(\w)-\n(\w)', r'\1\2', txt)      # corta-palabras al final de linea
    # unir las lineas visuales del PDF en parrafos
    out = []
    for linea in txt.split('\n'):
        l = linea.strip()
        if not l:
            out.append('')
        elif out and out[-1] and not re.search(r'[.!?:;»")\]]$', out[-1]):
            out[-1] += ' ' + l
        else:
            out.append(l)
    txt = '\n'.join(out)
    txt = re.sub(r'\n{3,}', '\n\n', txt)
    return txt.strip()

def extraer(ruta):
    import pymupdf
    doc = pymupdf.open(ruta)
    partes, vacias = [], 0
    for pag in doc:
        t = pag.get_text("text")
        if len(t.strip()) < 20:
            vacias += 1
        partes.append(t)
    doc.close()
    return limpiar('\n\n'.join(partes)), len(partes), vacias

def convertir(ruta, salida=None):
    if not os.path.isfile(ruta):
        print(f"NO EXISTE: {ruta}")
        return False
    txt, npag, vacias = extraer(ruta)
    if len(txt) < 200:
        print(f"ESCANEADO (o sin texto): {os.path.basename(ruta)}")
        print("   Este PDF son imagenes. Necesita OCR (Tesseract) para pasar a texto.")
        return False
    if vacias > npag * 0.6:
        print(f"AVISO: {vacias} de {npag} paginas sin texto (posible PDF mixto/escaneado).")
    if not salida:
        salida = os.path.splitext(ruta)[0] + '.txt'
    with open(salida, 'w', encoding='utf-8') as f:
        f.write(txt)
    print(f"OK  {os.path.basename(salida)}  {len(txt):,} caracteres  ({npag} paginas)")
    return True

def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    objetivo = sys.argv[1]
    salida = sys.argv[2] if len(sys.argv) > 2 else None
    if os.path.isdir(objetivo):
        pdfs = glob.glob(os.path.join(objetivo, '*.pdf')) + glob.glob(os.path.join(objetivo, '*.PDF'))
        if not pdfs:
            print("No hay PDF en esa carpeta.")
            return
        bien = sum(convertir(p) for p in pdfs)
        print(f"\n{bien} de {len(pdfs)} convertidos.")
    else:
        convertir(objetivo, salida)

if __name__ == '__main__':
    main()
