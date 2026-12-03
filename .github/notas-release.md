OCR de jeroglíficos egipcios impresos y de inscripciones con salida en **Manuel de Codage (MdC)**, con el diccionario y el corpus de **OpenGlyph** integrados.

## Descargas

| Archivo | Para |
|---|---|
| **HieroOCR-windows-x64.zip** | Windows 10/11 de 64 bits. Descomprímelo y haz doble clic en `hieroocr.exe`; arrastra a la ventana una imagen, un PDF, un texto MdC o un proyecto `.hieroocr`. También funciona desde la consola (`hieroocr -h`). |
| **HieroOCR-android.apk** | Android 7.0 o posterior (móvil y tableta). Ábrelo en el móvil y permite instalar aplicaciones de origen desconocido. |
| **HieroOCR-macos.dmg** / **HieroOCR-macos.zip** | macOS 11 o posterior (Intel y Apple Silicon). Sin firmar: la primera vez, clic derecho › Abrir. |
| **HieroOCR-ios.ipa** | iPhone y iPad, sin firmar: hay que firmarla con tu Apple ID (p. ej. con Xcode o Sideloadly) para instalarla. |
| **HieroOCR-ios-simulador.zip** | Para el simulador de iOS de Xcode. |

## Novedades de la 1.1

- **Modelo entrenado con un libro real**: 3 597 signos de E. A. W. Budge, *An Egyptian Reading Book* (1896), revisados a mano. En sus páginas reservadas el acierto pasa del 75,7 % al **98,8 %**, y el sentido de lectura se detecta bien.
- **Inscripciones**: columnas, renglones y signos que se leen de derecha a izquierda; estelas, papiros y paredes.
- **Buscar en el diccionario** uno o varios signos seleccionados, como en hieroglyphs.ai, o **rodeando** una zona con el dedo o el lápiz.
- Al elegir una palabra del diccionario, su **transliteración y traducción se escriben en la página** bajo los jeroglíficos.
- **Proyectos `.hieroocr`**: guardan las páginas, los signos corregidos y las traducciones, y se vuelven a abrir.
- **Exportar MdC** con las transliteraciones (`+t`) y traducciones (`+l`) de cada palabra.
- **Corpus de OpenGlyph** navegable y apertura de textos MdC.
- Marcas en rojo del **inicio de frase** y de los **verbos**.
- Lista completa de Gardiner para elegir un signo al corregir.
- Versiones para **macOS e iOS**.

## Qué hace

- Reconoce los signos de páginas impresas (PDF, JPG, PNG…) y escribe el MdC, con cuadrados, renglones, páginas y pasajes subrayados (`$r … $b`).
- Interfaz para revisar y corregir: cada corrección se aprende como plantilla y mejora las páginas siguientes.
- Diccionario (~12 300 entradas) y corpus (438 textos) de OpenGlyph: búsqueda por signos, transliteración o traducción, y lectura de cada renglón.

El modelo entrenado con fotografías (`make entrenar-fotos`) no se incluye porque su conjunto de datos no tiene licencia. El APK está firmado con una clave de depuración.
