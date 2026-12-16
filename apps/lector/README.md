# SurfaceLector

Lector de libros para **Surface RT 1 / Surface 2** (ARM32, Windows RT 8.1),
hecho en C a medida para ese equipo: EPUB, FB2, HTML y TXT, con diccionario
offline y pensado para usarse con los dedos, sin teclado.

> El PDF no se abre directo en la tablet (no existe motor PDF para Windows RT).
> Se convierte a TXT en el PC con `pdf2libro.py` en segundos — ver abajo.

## Qué hace

- **Barra fija abajo, siempre visible:** `< Atras` · `Diccio` · `Opciones` · `Subrayar` · `Adelante >`.
  Pasar de página es **solo con las flechas**; tocar el texto nunca cambia de hoja.
- **Tocar una palabra** = se subraya y sale su significado al instante.
- **Diccionarios offline** (van junto al `.exe`):
  - Español: **74.726 palabras** (definiciones del Wikcionario).
  - Inglés → español: **75.257 palabras** (FreeDict + WikDict).
  - Resuelve plurales y conjugaciones solo (`victories`→victory, `went`→ir).
  - Si no encuentra la palabra en el idioma activo, prueba el otro solo.
- **Mis palabras:** cada consulta queda guardada con su significado y la frase
  donde salió (botón `Palabras`, tecla `V`).
- **Buscar en el libro con teclado en pantalla** para tablets sin teclado físico.
- **Capítulos:** botones `Cap<` / `Cap>` y salto tocando la línea de progreso.
- **Fuente a elegir** por libro: Georgia, Times o Arial; tamaño e interlineado propios.
- **Marcadores**, índice del libro, recientes, búsqueda, auto-avance y modo noche.
- **Al abrir, entra solo en el último libro y la última página** (guarda al pasar hojas).
- Icono propio: un librito abierto.

## Uso rápido

1. Copia la carpeta completa del lector a `C:\Users\surface\Documents\`
   (el `.exe` y los dos `dict_*.dic` **juntos en la misma carpeta**).
2. Abre `SurfaceLector.exe` **desde esa carpeta**. No lo abras desde la USB
   (Windows RT lo bloquea) ni con un acceso directo viejo.
3. Botón **Abrir** (arriba) para elegir el libro. ¡Listo!

> Los diccionarios no van en este repo (son archivos generados, ~13 MB).
> Se generan con los scripts de abajo. Los datos vienen del Wikcionario
> y de WikDict/FreeDict bajo licencia **CC BY-SA**.

## PDF → TXT (en el PC)

Necesitas Python 3 y PyMuPDF (`pip install pymupdf`):

```
python pdf2libro.py archivo.pdf            -> crea archivo.txt
python pdf2libro.py "C:\ruta\a\carpeta"    -> convierte todos los PDF de la carpeta
```

Arrastra el PDF sobre el `.bat` si lo tienes, o usa el comando. Los PDF
escaneados (fotos sin texto) necesitan OCR (Tesseract) y no se convierten así.

## Compilar (para la tablet, ARM32)

Requisitos: [llvm-mingw](https://github.com/mstorsjo/llvm-mingw) con target
`armv7-w64-mingw32`.

```powershell
# icono (opcional, librito) — genera lector.ico con make_icon.py (Pillow)
armv7-w64-mingw32-windres lector.rc -O coff -o lector_arm.o
armv7-w64-mingw32-clang lector.c epub.c miniz.c miniz_tdef.c miniz_tinfl.c miniz_zip.c lector_arm.o -municode -mwindows -static -lcomdlg32 -lgdi32 -lshell32 -O2 -o SurfaceLector.exe
```

Para probar en un PC Windows (x86_64) cambia el prefijo por
`x86_64-w64-mingw32-` (los `.o` de windres son por arquitectura).

Firmar el binario (en Windows):

```powershell
Set-AuthenticodeSignature -FilePath SurfaceLector.exe -Certificate (Get-ChildItem Cert:\CurrentUser\My -CodeSigningCert)
```

## Generar los diccionarios

Formato binario propio: `[n:4][offsets:4*n][palabra\0def\0def\0\0]…`,
búsqueda binaria sobre los índices. El lector busca `dict_XX.dic` en
`Documents`, `Documents\SurfaceLector`, `Desktop`, `Downloads` y junto al exe.

```powershell
# Español (desde el dump de Wikcionario)
python makedict.py eswikt.xml.bz2 dict_es.dic es

# Inglés -> español: FreeDict (TEI) y luego fusión con WikDict (SQLite)
python makedict_freedict.py eng-spa.tei dict_en.dic
python makedict_wikdict.py dict_en.dic en-es.sqlite3 dict_en_final.dic
```

- `makedict.py` — limpia el wikitexto (notas `<ref>`, plantillas, entidades) y
  conserva la definición más completa si una palabra está duplicada.
- `makedict_freedict.py` — convierte el TEI de FreeDict/WikDict a nuestro `.dic`.
- `makedict_wikdict.py` — fusiona un `.dic` existente con `en-es.sqlite3` de
  WikDict (tabla `simple_translation`), sin repetir definiciones (máx. 5).

## Estructura

| Archivo | Qué es |
|---|---|
| `lector.c` | Todo el programa: UI, texto, diccionario, paneles |
| `epub.c` / `epub.h` | Extractor EPUB/FB2/HTML → texto + índice |
| `miniz*.c/h` | ZIP/DEFLATE (miniz), para abrir EPUB |
| `lector.ico`, `lector.rc`, `make_icon.py` | Icono de librito |
| `pdf2libro.py` | PDF → TXT en el PC (PyMuPDF) |
| `makedict*.py` | Generadores de diccionarios offline |
| `SurfaceLector.exe` | Binario ARM32 firmado, listo para copiar |

## Licencia

Código propio bajo la misma licencia del repo (ver `LICENSE` en la raíz).
Diccionarios generados desde Wikcionario/WikDict bajo **CC BY-SA** —
comparte igual si los redistribuyes.
