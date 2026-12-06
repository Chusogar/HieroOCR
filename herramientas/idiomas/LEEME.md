# Idiomas de la interfaz

HieroOCR se puede usar en **castellano**, **inglés**, **francés** y **alemán**.

- **En el código**, cada texto visible se escribe en castellano, dentro de una función que lo traduce:
  - `T("…")` en C;
  - `TR("…")` en Objective-C, que devuelve un `NSString`;
  - `t("…")` en el Java de Android, que llama a `T` mediante JNI.
- **Las traducciones** están en `traducciones.tsv`, con cuatro columnas: `es`, `en`, `fr` y `de`. Cada texto se escribe tal cual aparece en el código, con sus `\n`, `\"`, etc.
- **La tabla de la app** se genera a partir de ese archivo en `src/idiomas_tabla.h` y se compila dentro de la aplicación. Por eso no hay que empaquetar ningún archivo de datos.

## Añadir o cambiar textos

```sh
python3 herramientas/idiomas/extraer.py   # añade a traducciones.tsv los textos nuevos y quita los que ya no se usan
# … rellenar en traducciones.tsv las columnas en, fr y de de las filas nuevas …
python3 herramientas/idiomas/generar.py   # vuelve a escribir src/idiomas_tabla.h
```

`generar.py` comprueba que cada traducción tenga los mismos `%s`, `%d`, etc. que el original y en el mismo orden. También dice cuántos textos quedan sin traducir. Mientras un texto no tiene traducción, se muestra en castellano.

## Qué idioma se usa

- **La primera vez**, el idioma del sistema (`SDL_GetPreferredLocales`). Si no es ninguno de los cuatro, inglés.
- **Al cambiarlo:** el botón **Idioma** de la pantalla de inicio, o el de la barra (`Idioma: ES`), pasa al siguiente idioma. La elección se guarda en `idioma.txt`, dentro de la carpeta de datos del usuario.
- **Para pruebas:** `HIEROOCR_IDIOMA=es|en|fr|de` lo fuerza.

La línea de órdenes (`hieroocr` sin `-g`), el diccionario y el corpus de OpenGlyph no se traducen. Las traducciones de OpenGlyph están en inglés, y las descripciones de la lista de Gardiner también.
