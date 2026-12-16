/* epub.h - carga de libros (EPUB/FB2/HTML) a texto plano UTF-16 */
#ifndef EPUB_H
#define EPUB_H
#include <windows.h>

typedef struct { wchar_t *titulo; int off; } TocEnt;

/* extensiones que entiende */
int esFormatoLibro(const wchar_t *ruta);

/* lee un archivo entero a memoria (malloc); devuelve NULL si falla */
BYTE *leerArchivoW(const wchar_t *ruta, DWORD *tam);

/* Carga el libro. Devuelve 1 si ok. texto/len en UTF-16 (malloc, sin \0 doble),
   toc en malloc (titulos en malloc). titulo = nombre del libro si existe. */
int libroCargar(const wchar_t *ruta, wchar_t **texto, int *len,
                TocEnt **toc, int *ntoc, wchar_t *titulo, int titMax);
void tocLiberar(TocEnt *t, int n);

#endif
