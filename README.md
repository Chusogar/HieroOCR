# hieroocr — OCR de jeroglíficos egipcios a MdC

Programa en C con SDL2. Lee un **PDF** o una **imagen** (JPG, PNG, TIFF…) con texto
jeroglífico y escribe la transcripción en **Manuel de Codage** (MdC), lista para pegar
en JSesh. Funciona con páginas de libro impresas y también con **papiros, estelas,
relieves y fotos de paredes**, en **renglones o en columnas**, y en los **dos sentidos
de lectura**: lo decide mirando hacia dónde miran los signos (ver
[Inscripciones](#inscripciones-columnas-y-sentido-de-lectura)).

Funciona en **Linux, Windows y macOS**, y en **Android, iPhone y iPad**, donde puede
abrir imágenes y PDF del dispositivo o fotografiar la página con la cámara (ver
[Android](#android) y [macOS, iPhone y iPad](#macos-iphone-y-ipad)). Está en Google
Play (prueba interna) y en [Releases](https://github.com/Chusogar/HieroOCR/releases).

Lleva integrados el **diccionario y el corpus de [OpenGlyph](OpenGlyph/)**: se puede
buscar un signo o una combinación de signos (como en hieroglyphs.ai), ver la lectura de
cada renglón reconocido, y el corpus ayuda al OCR a elegir entre signos parecidos (ver
[OpenGlyph](#diccionario-y-corpus-de-openglyph)).

```
hieroocr -p 71 moldenke.pdf -o pagina71.mdc      # una página
hieroocr -p 71-92 moldenke.pdf -o texto.mdc      # un rango de páginas
hieroocr -g moldenke.pdf                         # interfaz para revisar y enseñar
```

**Cómo se trabaja**: abres una imagen o un PDF (sólo se muestra, no se reconoce) →
marcas con **Zona** lo que quieres reconocer, o **Toda la página** → revisas los signos
(colores según la seguridad, cinco candidatos, lista completa de Gardiner) → buscas
palabras en el diccionario seleccionando signos o **rodeándolos con el dedo** → al
elegir una palabra, su **transliteración y traducción se escriben en la página** →
guardas el trabajo como **proyecto `.hieroocr`** o lo **exportas a MdC** con las
traducciones.

## Novedades de la versión 1.1

- **Modelo entrenado con un libro real**: 3 597 signos de Budge, *An Egyptian Reading
  Book* (1896), revisados a mano. En sus páginas reservadas el acierto pasa del 75,7 %
  al **98,8 %** ([detalles](#entrenamiento-con-una-edición-impresa-budge-an-egyptian-reading-book-1896)).
- **Sólo se reconoce lo marcado con Zona** (o *Toda la página*), no al abrir el archivo.
- **Inscripciones**: columnas, renglones y lectura de derecha a izquierda.
- **Diccionario como en hieroglyphs.ai**: seleccionar uno o varios signos, o
  **rodearlos** con el dedo o el lápiz, y buscarlos.
- **Transliteración y traducción escritas en la página** bajo los jeroglíficos.
- **Proyectos `.hieroocr`** y **exportación a MdC** con `+t` (transliteración) y `+l`
  (traducción).
- **Corpus de OpenGlyph** para leer y abrir textos MdC propios.
- **Frases y verbos** marcados en rojo; **lista de Gardiner** para elegir un signo.
- Versiones para **macOS e iOS**.

| | |
|---|---|
| ![Página recién abierta, sin reconocer, con el aviso de pulsar Zona](docs/capturas/abrir-sin-reconocer.png) | ![La misma página reconocida con Zona → Toda la página: 570 signos con su código, barras rojas de inicio de frase y círculos rojos en los verbos](docs/capturas/zona-toda-la-pagina.png) |
| Al abrir, sólo la imagen | **Zona → Toda la página**: reconocida, con frases y verbos |
| ![Signos rodeados con un trazo a mano y su búsqueda en el diccionario](docs/capturas/rodear.png) | ![Palabra aplicada: bajo los signos se escribe su transliteración «ỉn» y su traducción «by, so says»](docs/capturas/traduccion-en-pagina.png) |
| **Rodear** signos y buscarlos | La palabra elegida, **escrita en la página** |

![Interfaz de hieroocr revisando la página 67 de Moldenke: cada signo con su código Gardiner, coloreado según la seguridad, y abajo los candidatos con su valor fonético y el MdC del renglón](hieroocr_interfaz.png)

## Cómo funciona

1. **Entrada**: las imágenes se cargan con SDL2_image. Los PDF se rasterizan con
   `pdftoppm` (poppler-utils), por defecto a 300 ppp; en Android, con `PdfRenderer`.
2. **Binarización** por el método de Otsu. En las fotos (`-B`, y siempre en Android
   con imágenes de la cámara o la galería) antes se **corrige la iluminación**: se
   estima el brillo del papel por bloques, se suaviza y se divide cada píxel por él,
   con lo que desaparecen las sombras y el degradado de luz. En una foto simulada de
   la página 72 de Moldenke (luz lateral, sombra del móvil, ruido y JPEG) el MdC
   coincide en un 87 % con el de la página escaneada, frente al 25 % sin corregir; en
   una página ya limpia la corrección no cambia nada.
3. **Renglones** por perfil de proyección horizontal. Se unen los fragmentos de un
   mismo renglón y se descartan las bandas bajas, como los números de página.
4. **Subrayados**: los trazos horizontales más largos que 1,2 renglones se borran y se
   recuerdan. Los signos que quedan encima salen entre `$r … $b`, porque en las ediciones
   así se marca la tinta roja.
5. **Signos**: componentes conexas con un radio de unión pequeño, para soldar trazos
   rotos. Se filtran motas, restos de subrayado y marcas de lápiz.
6. **Clasificación**: cada signo se normaliza a 40×40 y se compara con todas las
   plantillas. La puntuación combina la distancia de chamfer, la correlación de las
   imágenes suavizadas, la proporción ancho/alto y la altura relativa al renglón
   (menor = mejor). Se guardan los 5 mejores candidatos.
7. **MdC**: los signos que se solapan en horizontal forman un cuadrado. Dentro del
   cuadrado se apilan con `:` y los que comparten piso se unen con `*`. Los cuadrados
   se separan con `-`, cada renglón acaba en `!` y cada página en `!!`.

## Frases y verbos

Con **Frases y verbos** (activado por defecto) el texto jeroglífico se marca en rojo,
en la página reconocida, en el lector de textos y en la vista **Palabras**:

- una **barra roja** delante de la palabra que **abre una frase**: las partículas y
  palabras que suelen encabezar oración o proposición en egipcio medio (iw, isT, mk,
  ix, kA, xr, ir «en cuanto a, si», las negaciones nn y bn, los pronombres
  independientes ink, ntk, ntf, nts, xft «cuando», HAt-sp «año de reinado», HA
  «ojalá»), y el principio de cada rúbrica (texto en rojo, subrayado en la edición).
  En un texto de derecha a izquierda la barra va a la derecha; en una columna, encima;
- un **círculo rojo** alrededor de cada **verbo**.

![Texto ADMONIT del corpus de OpenGlyph en el lector: cada renglón con sus signos, el MdC, la transliteración y la traducción; barras rojas al inicio de frase y círculos rojos en los verbos](docs/capturas/corpus-lector.png)

El diccionario de OpenGlyph no dice qué clase de palabra es cada entrada, así que es una
aproximación (`src/grammar.c`): es verbo si su traducción (al estilo de Faulkner)
empieza por un verbo inglés («hear», «give, put», «be strong», «(to) hide»); cuando la
palabra inglesa también es nombre («work», «praise») decide el determinativo final de la
grafía (piernas D54, brazo con palo D40, hombre con la mano en la boca A2... = verbo).
Sólo cuentan las palabras de dos o más signos que el lector encuentra en el diccionario
(así que verbos escritos con un solo signo, como D36 o D4, no se marcan), y muchas
frases empiezan directamente por el verbo sin ninguna palabra que lo indique.

## Textos: el corpus de OpenGlyph y archivos MdC

El botón **Textos** abre los **429 textos del corpus de OpenGlyph** (11 374 renglones,
1117 con traducción), con un buscador por nombre. Cada texto se lee renglón a renglón:
los signos dibujados, el MdC, la transliteración y la traducción cuando las hay, y con
**Palabras** la lectura por palabras del diccionario. Tocar signos los pone en una
barra de búsqueda (el número del renglón lo elige entero) y **Buscar** los busca en el
diccionario.

También se puede abrir un **texto propio en MdC** (`.mdc`, `.gly` o `.txt`, por ejemplo
exportado de JSesh): con **Abrir**, arrastrándolo a la ventana, «Abrir con» en el móvil
o `hieroocr -g texto.mdc`. Se lee igual que los del corpus. El MdC se interpreta con
tolerancia: códigos Gardiner (`G17`) y fonéticos (`nfr`, `ra`), separadores `- : * &`,
comentarios `++…+s`, colores `$r $b`, cartuchos `<1 … 2>`, espejos `\`; lo que no se
reconoce sale como **?**. En la terminal, `hieroocr texto.mdc` escribe cada renglón con
sus signos y su lectura por palabras.

<img src="docs/capturas/texto-mdc.png" alt="Un archivo MdC propio abierto en el lector: cuatro renglones dibujados con su MdC y las palabras del diccionario; un código desconocido sale como ?" width="640">

**Abrir como página** (en el lector) convierte el texto, del corpus o propio, en un
documento como los escaneados. Sus signos se dibujan con la fuente de jeroglíficos,
respetando los cuadrados (`:` apila y `*` pone al lado), en páginas de hasta 26
renglones de 30 cuadrados como mucho (un renglón más largo sigue en el siguiente).
Cada signo lleva ya su código, en azul como corregido. Desde ahí funciona todo lo de
las páginas: **Rodear**, **Varios**, **Palabras**, poner traducciones en la página,
**Marcar signo**, **Deshacer**/**Rehacer**, **Guardar proyecto**, **Exportar MdC** y
**Exportar plantilla** en PDF o HTML. En la plantilla, la traducción del renglón sale
del propio corpus.
**Zona**, **Otra zona**, **Sentido** y **Texto** vuelven a reconocer la imagen con el
OCR, como en cualquier página, y se pueden deshacer.

## Inscripciones, columnas y sentido de lectura

Si la imagen no parece una página de libro (no salen varios renglones con muchos
signos), o con `--inscripcion`, se trata como una inscripción:

1. **Umbral local** (Sauvola): el umbral de cada píxel sale de su entorno, así que
   aguanta sombras, texturas y fondos de color. Se prueban las dos polaridades y se
   queda la que da signos menos extensos que el fondo y sin el grano de la piedra: así
   funcionan también los **signos claros sobre piedra oscura**. Si quedan muchas motas,
   se suaviza la imagen antes.
2. **Enderezado**: si la foto está torcida (hasta 15°), se gira hasta que los
   renglones, las columnas y los filetes quedan alineados.
3. **Filetes**: las rayas largas y finas que separan registros y columnas se detectan,
   se borran y sirven para cortar la zona en **celdas**.
4. En cada celda se decide si el texto va en **renglones o en columnas** (por su forma
   y por los huecos de los perfiles de proyección) y se separan.
5. Se descartan las bandas que no son texto: las que no tienen el grosor del cuadrado
   típico de la página (figuras, escenas, ofrendas) y las que tienen pocos signos o
   casi toda su tinta en piezas demasiado grandes.

**Sentido de lectura**: los signos con cara (personas, animales, pájaros) miran hacia
el principio del texto. Cada signo se compara con las plantillas tal cual y reflejado;
si en un renglón o una columna encajan claramente mejor los reflejados, se lee de
derecha a izquierda, los signos se reconocen reflejados y las columnas se recorren de
derecha a izquierda. Los renglones con pocos signos con cara siguen a la mayoría de la
página. El MdC sale siempre en orden de lectura. Una página de Moldenke reflejada en
espejo da exactamente el mismo MdC que la original.

En columnas, los signos que comparten altura van en el mismo cuadrado (`*`) y cada
columna acaba en `!`, como un renglón.

En la interfaz sólo se reconoce lo que marques con **Zona**, así que basta con encerrar
el texto si la imagen tiene más cosas (una diapositiva, una foto con varios bloques);
en la terminal, `--zona X0,Y0,X1,Y1`. Con `--columnas`, `--renglones` o `--sentido izq-der|der-izq` se fuerza lo que
haga falta, y lo mismo con los botones **Texto** y **Sentido** de la interfaz.

Lo que se puede esperar: en un papiro o una copia dibujada (signos completos y
oscuros) los renglones, las columnas y el sentido salen bien y muchos signos también.
En **relieves y piedra** la segmentación y el sentido suelen salir bien, pero cada
signo es una silueta incompleta (sombras y brillos del tallado) y el reconocimiento es
mucho más pobre: el resultado es un borrador para corregir, y conviene usar
**Aprender** con unos cuantos signos de la misma pieza y **Reclasificar**.

`HIEROOCR_DEPURAR=carpeta` guarda la imagen binarizada con los renglones (azul), las
columnas (verde) y los de derecha a izquierda (rojo), y explica en la terminal cada
decisión.

## Entrenamiento del modelo

El modelo que viene con el programa (`datos/modelo.hmod`) se entrena con tres fuentes
de signos: los dibujos de la lista de Gardiner, signos impresos de una edición real
(Budge) y, opcionalmente y sólo en local, fotografías de estelas.

### Entrenamiento con la lista completa de Gardiner

`datos/gardiner.tsv` contiene **4499 signos**: los **1072 signos de Gardiner** del bloque
básico de Unicode y los **3427 signos «core» de la lista extendida** (Unicode 16, bloque
Egyptian Hieroglyphs Extended-A). Cada uno lleva código, punto Unicode, sección, valores
fonéticos, descripción, **subgrupo** (A-01 *Man, seated*, A-02 *Man, standing*…),
**forma** (alto y estrecho, bajo y ancho o cuadrado) y **tamaño** (pequeño, mediano o
grande). Sus fuentes son:

- [Wikipedia: *List of Egyptian hieroglyphs*](https://en.wikipedia.org/wiki/List_of_Egyptian_hieroglyphs),
  secciones A–NU9: código, Unicode, fonograma y descripción. Las 575 filas extraídas
  coinciden una a una con `UnicodeData.txt`.
- [Wikipedia: *Gardiner's sign list*](https://en.wikipedia.org/wiki/Gardiner%27s_sign_list)
  y [*Egyptian biliteral signs*](https://en.wikipedia.org/wiki/Egyptian_biliteral_signs) /
  [*triliteral signs*](https://en.wikipedia.org/wiki/Egyptian_triliteral_signs) /
  [*uniliteral signs*](https://en.wikipedia.org/wiki/Egyptian_uniliteral_signs):
  valores fonéticos de todas las secciones.
- `UnicodeData.txt`: códigos y puntos Unicode de las secciones O–Aa. La página de
  Wikipedia no se pudo leer más allá de NU9, así que esos signos no tienen descripción.
- [`Unikemet.txt`](https://www.unicode.org/Public/UCD/latest/ucd/Unikemet.txt) (base de datos
  de Unicode, licencia de Unicode): los signos de la lista extendida, con su descripción,
  valores fonéticos y código (el de JSesh/Hieroglyphica si lo tiene, p. ej. `A124`; si no,
  el de Unicode, p. ej. `A1D`), y el subgrupo de todos los signos (`kEH_Cat`). Los 568
  signos «non-core» no se incluyen: no tienen descripción ni dibujo verificados.
- [NewGardiner](https://github.com/nederhof/newgardiner) (M.-J. Nederhof, OFL 1.1): la forma
  y el tamaño se calculan con la caja de cada signo en esta fuente, que también dibuja en
  la interfaz los signos extendidos que Noto no tiene (`datos/NewGardiner.ttf`).

La lista se regenera con `python3 herramientas/gardiner/generar.py Unikemet.txt NewGardiner.ttf`
(conserva las filas de los signos básicos). Los signos extendidos están en la lista para
elegirlos y buscarlos, pero el modelo de reconocimiento sigue siendo el de los básicos.

Para entrenar:

```
make entrenar            # o: ./hieroocr --entrenar [-L lista.tsv] [-f fuente.ttf] [-m modelo.hmod]
```

Para cada signo de la lista se dibuja su glifo y se generan **11 variantes** que imitan
cómo cambia un signo impreso de una edición a otra: original, contorno fino, contorno
grueso, trazo grueso, trazo fino, girado ±4°, más ancho, más estrecho y contorno girado
±3°. Se guardan normalizadas (40×40, 1 bit/píxel) en `datos/modelo.hmod`, unas 10 700
plantillas en ~2,5 MB. El modelo se carga solo al arrancar y ya no hace falta la fuente
ni `UnicodeData.txt` para reconocer.

Al terminar se evalúa con **muestras nuevas**: otra resolución (56 px en lugar de 96) y
estilo, giro, proporción y ruido de bordes aleatorios. También se puede repetir con
`./hieroocr --evaluar`.

| | acierto 1º | entre los 5 primeros |
|---|---|---|
| sin entrenar (1 plantilla por signo) | 71,5 % | 88,1 % |
| modelo entrenado (11 variantes) | **82,4 %** | **93,7 %** |

Los fallos que quedan son sobre todo signos casi gemelos: C6/C7, D4/D5, V30/V31 (cesto
sin o con asa), S40/S41, NL7/NL8 (emblemas en espejo)… `HIEROOCR_FALLOS=1 ./hieroocr --evaluar`
los lista.

**Límite del entrenamiento sintético:** el modelo aprende a reconocer *los dibujos de la
fuente* con variaciones de grosor, giro y proporción. Una tipografía antigua con otro
diseño de los signos (como la de Moldenke, 1898) sigue necesitando las plantillas
aprendidas de la propia edición, que se crean con la interfaz. En la página 67 de
Moldenke el modelo acierta algunos signos más y falla otros, sin una mejora clara. En
cambio, un solo junco M17 corregido a mano hizo reconocer 35 de una página.

### Entrenamiento con fotografías reales (EgyptianHieroglyphicText)

hieroocr puede entrenarse también con el conjunto de datos de
**R. Fuentes-Ferrer, J. Duque-Domingo y P. J. Herrera**,
[EgyptianHieroglyphicText](https://github.com/rfuentesfe/EgyptianHieroglyphicText):
9 704 fotografías de jeroglíficos en estelas de piedra (relieve o pintura), en
310 carpetas por código de Gardiner. No es un modelo ya entrenado (los autores usan
redes neuronales), sino datos etiquetados, que hieroocr convierte en plantillas:

```
make entrenar-fotos      # descarga el conjunto en terceros/ y crea datos/modelo_fotos.hmod
# o bien: ./hieroocr --entrenar -D ruta/EgyptianHieroglyphicText/dataset -m datos/modelo_fotos.hmod
```

Como son fotos con luz y sombras y no tinta sobre papel, de cada una se extrae el
**contorno** del signo: suavizado, bordes de Sobel con umbral adaptativo (el 26 % de
píxeles con más gradiente) y limpieza de manchas. Cada contorno entra en el modelo tal
cual y girado ±2°, junto a las variantes de la fuente y los signos de Budge: unas
43 000 plantillas. Tarda alrededor de un minuto.

Las plantillas de fotos sólo se usan en **inscripciones** (piedra, relieve, papiro,
fotos de paredes: cuando la imagen no se trata como página de libro), y ahí cada signo
puntúa con la media de sus **dos mejores plantillas**, lo que resiste mejor el ruido de
las fotos. El **sentido de lectura** lo siguen votando sólo la fuente y las ediciones
impresas, porque en las fotos hay signos mirando a los dos lados; ya decidido, los
signos se reconocen con las fotos.

Evaluación con **1 de cada 5 fotos reservadas** (no usadas al entrenar):
`./hieroocr --evaluar -D …/dataset`

| | acierto 1º | entre los 5 primeros |
|---|---|---|
| sólo la fuente | 6,4 % | 15,6 % |
| fuente + 7 887 fotos (versión anterior) | 51,9 % | 79,2 % |
| fuente + 7 887 fotos (umbral de bordes, giros ±2°, dos mejores plantillas) | **60,6 %** | **83,8 %** |

De los 8,7 puntos ganados, unos 3 vienen del umbral de bordes, 4 de puntuar con las dos
mejores plantillas y 2 de las variantes giradas.

Como las fotos sólo intervienen en las inscripciones, en una página impresa los dos
modelos dan lo mismo (81,5 % en las muestras sintéticas de la fuente):

- `datos/modelo_fotos.hmod` (fuente, Budge y fotos): se carga **por defecto si
  existe**. Es el mejor para estelas, relieves y paredes.
- `datos/modelo.hmod` (fuente y Budge): el que se distribuye.

En una estela entera el resultado depende además de la segmentación: en relieve, un
signo sale a menudo partido en trozos (sombras y brillos del tallado), y esos trozos no
se reconocen bien aunque el signo entero sí se reconocería. **Marcar signo** sirve
para juntarlos.

El repositorio de los datos no declara una licencia, así que ni las fotos ni el modelo
derivado de ellas se distribuyen aquí: se descargan y se entrenan en local. Si los usas
en un trabajo, cita a los autores:

> R. Fuentes-Ferrer, J. Duque-Domingo, P. J. Herrera (2025). *Recognition of Egyptian
> Hieroglyphic Texts through Focused Generic Segmentation and Cross-Validation Voting*.
> Applied Soft Computing, 171, 112793. https://doi.org/10.1016/j.asoc.2025.112793

### Entrenamiento con una edición impresa: Budge, *An Egyptian Reading Book* (1896)

El modelo incluye **3 597 signos recortados de un libro real**: E. A. Wallis Budge,
*An Egyptian Reading Book for Beginners* (Londres, 1896; dominio público, escaneado
por Internet Archive), impreso con la tipografía jeroglífica de Holzhausen (Viena),
la misma de muchas gramáticas y ediciones de finales del XIX y principios del XX.
Están en `datos/ediciones/budge/<código>/` y `make entrenar` los añade al modelo
(`-I datos/ediciones/budge`) como plantillas de «edición impresa», que pesan algo
más que las de la fuente y conservan su alto relativo al renglón.

Cómo se hicieron (herramientas en `herramientas/ediciones/`):

1. Se reconocieron las 332 páginas jeroglíficas (63-394) con el modelo anterior,
   exportando cada signo (`HIEROOCR_EXPORTAR_SIGNOS=carpeta`): 265 000 recortes.
2. Se quitaron las letras (las transliteraciones del pie de página, con la capa de
   texto del PDF y la altura de los renglones) y se **agruparon** los 88 500 signos
   restantes en 1 500 racimos de formas casi iguales (`cargar.py`, `agrupar.py`).
3. Cada racimo se **revisó a ojo** con láminas (`mosaico.py`, `zoom.py`): el código
   propuesto por el reconocedor se corrigió donde estaba mal (p. ej. la espiral *w*
   Z7, que salía como Aa1; el brazo *ꜥ* D36, que salía como M3/F18; el buitre G1,
   que salía como búho G17) y se descartó lo dudoso, las letras, números y signos
   pegados. Las decisiones están en `revision_budge.txt`. Quedan 68 signos
   frecuentes (Z1, X1, N35, M17, D21, G17, Z7, G1, D36, I9, S29, B1, A1, A2...).
4. De cada racimo se guardan hasta 6 ejemplos (≤ 150 por signo) de las páginas
   de entrenamiento (`etiquetar.py`); las páginas 65, 70, 75... (1 de cada 5)
   se reservan para medir.

Acierto en las **66 páginas reservadas** (11 727 signos de esos 68 códigos;
`evaluar.sh` y `puntuar.py`):

| | 1er candidato | código final (con el corpus) | entre los 5 primeros |
|---|---|---|---|
| modelo anterior (fuente Noto) | 52,8 % | 75,7 % | 84,7 % |
| con los signos de Budge | **98,8 %** | **98,8 %** | **99,9 %** |

| Antes (modelo de la fuente) | Con los signos de Budge |
|---|---|
| ![Página 100 del libro de Budge con el modelo anterior: renglones leídos de derecha a izquierda y muchos signos mal](docs/capturas/budge-antes.png) | ![La misma página con el modelo nuevo: lectura de izquierda a derecha y los signos bien reconocidos](docs/capturas/budge-despues.png) |

La página 100 (reservada, no usada al entrenar): antes se leía de derecha a izquierda
y con muchos signos mal; ahora el primer renglón sale `M17-G17-S29-N35-E34-N35…`, que
es la transliteración impresa al pie (*àm-sen un àn…*).

Las cifras valen para los signos frecuentes de esta tipografía; los signos raros,
que no están entre los 68, siguen dependiendo de la fuente. Con el modelo nuevo
el sentido de lectura de estas páginas se detecta bien (antes salía de derecha a
izquierda). En las muestras sintéticas de la fuente Noto el acierto apenas cambia
(82,4 % → 81,5 %).

Para que el corpus de OpenGlyph no estropee lo que ya se ve bien, un signo casi
idéntico a uno de la edición (puntuación < 0,03; `HIEROOCR_UMBRAL_EDICION`) ya no
se cambia al reordenar con el corpus: sin esto el corpus bajaba el acierto final de
99 % a 92 % en este libro (V31→D21, O34→N35, B1→A40...).

Para entrenar con otra edición: carpetas `<código>/<código>__<alto relativo>__*.png`
con el signo en negro sobre blanco, y `./hieroocr --entrenar -I carpeta`.

### Plantillas

- **Del modelo entrenado**: `datos/modelo_fotos.hmod` si existe, si no `datos/modelo.hmod`
  (fuente Noto en 11 variantes + signos impresos de Budge); véase arriba.
- **Un modelo propio** (escritorio): arrastra su archivo `.hmod` a la ventana (en macOS
  también con **Abrir**). Se comprueba, se copia a la carpeta de datos del usuario
  (`~/.local/share/HieroOCR/HieroOCR/` en Linux, `%APPDATA%\HieroOCR\HieroOCR\` en
  Windows, `~/Library/Application Support/HieroOCR/HieroOCR/` en macOS) y la interfaz lo
  usa desde ese momento y en los siguientes arranques. **Volver al modelo original**, en
  la pantalla de inicio, lo quita. En Android e iOS el `.hmod` se elige con **Abrir**.
  Con `-m` se usa el modelo indicado, como siempre.
- **De la fuente**, si no hay modelo: al arrancar se dibujan los 1071 signos de *Noto Sans Egyptian
  Hieroglyphs*. El código Gardiner de cada uno sale de su nombre en `UnicodeData.txt`
  (`EGYPTIAN HIEROGLYPH AA013` → `Aa13`). Unos 220 signos frecuentes tienen
  preferencia; con `-A` se tratan todos por igual.
- **Aprendidas**: cada vez que corriges un signo en la interfaz, su imagen se guarda en
  `plantillas/` (`G17__0.950__…png`). Como salen de la misma edición y tipografía,
  pesan bastante más que las de la fuente.

**Importante:** salvo en la tipografía de Holzhausen (Budge y ediciones parecidas), que
el modelo ya conoce, con solo las plantillas de la fuente el acierto es modesto, porque
la tipografía de cada edición difiere mucho del dibujo de Noto. El uso previsto es este:
corriges unas decenas de signos en las primeras páginas, pulsas **R** para reclasificar
y las páginas siguientes salen mucho mejor. En la prueba con Moldenke, enseñar **un solo**
junco (M17) hizo que se reconocieran 35 de una página que antes daba 1.

## Diccionario y corpus de OpenGlyph

La carpeta [`OpenGlyph/`](OpenGlyph/) contiene el proyecto OpenGlyph (LGPL): un
diccionario de unas 11 700 palabras (secuencia de signos → transliteración →
traducción) y un corpus de 438 textos en MdC. `OpenGlyph/exportar.py` los convierte a
`datos/openglyph_*.tsv` con códigos Gardiner, y hieroocr los carga al arrancar.

**Buscar un signo o una combinación**, como en hieroglyphs.ai:

```
hieroocr --buscar "G17 D21"        # códigos Gardiner (en cualquier orden de mayúsculas)
hieroocr --buscar "nfr-f:r"        # MdC con códigos fonéticos
hieroocr --buscar "G17 ? D21"      # ? = cualquier signo
hieroocr --buscar horizon          # transliteración (nfr, Axt) o palabra de la traducción
```

Salen primero las palabras del diccionario que coinciden exactamente, luego las que
empiezan por la secuencia y las que la contienen (ordenadas por frecuencia en el
corpus). La búsqueda es sólo en el diccionario: los textos del corpus se leen con
**Textos**.

En la **interfaz**, el botón **Diccionario** (tecla D) abre el buscador, con los
resultados dibujados en jeroglíficos. Al seleccionar un signo, el panel muestra la
**palabra** del diccionario a la que pertenece y la **lectura del renglón**: el renglón
se parte en palabras del diccionario (programación dinámica que prefiere palabras largas
y frecuentes), y si un renglón del corpus se le parece mucho, se indica cuál es y su
traducción. **Ampliar selección** (E) extiende la selección a los signos siguientes y
**Buscar en OpenGlyph** (B) busca esa combinación. Si se toca una palabra del
diccionario con el mismo número de signos que la selección, sus códigos se aplican a
la selección (y se aprenden como plantillas): así se corrige una palabra entera de un
toque. `--lectura` añade esa lectura al MdC como comentario `++…+s` tras cada renglón.

**El corpus ayuda al OCR**: con las frecuencias de pares de signos del corpus, cada
renglón se decodifica con Viterbi sobre los 5 candidatos de cada signo, combinando la
puntuación visual con la probabilidad de la secuencia. Con el modelo de la fuente, en
las 26 páginas de *Los dos hermanos* de Moldenke (11 635 signos), el acierto pasa del
**5,95 % al 8,96 %**, y eso sin usar los textos de *Los dos hermanos* del corpus, para
no hacer trampa (`HIEROOCR_CORPUS_EXCLUIR="Two Brothers"`). Se desactiva con
`--sin-corpus`; `HIEROOCR_LAMBDA` cambia el peso del corpus (0,012).

### Ventana flotante: buscar jeroglíficos de cualquier programa

En Windows, macOS y Linux, el botón **Flotante** (o `hieroocr --flotante`) deja en la
pantalla un botón redondo con el ojo de Horus, **siempre encima** de las demás ventanas.
Con un PDF abierto en Adobe Acrobat (o en cualquier otro programa):

1. Pulsa el botón flotante: la pantalla se fotografía y se muestra congelada.
2. **Rodea con el ratón** los jeroglíficos que quieras buscar. Se reconocen sólo esos
   signos, como con **Rodear**.
3. El diccionario se abre en una columna al lado contrario de lo rodeado, y la pantalla
   de verdad vuelve a verse. Al cerrarlo (o con Esc) vuelve el botón flotante.

El botón se mueve arrastrándolo (la posición se guarda) y se cierra con el clic derecho;
si se abrió desde la aplicación, vuelve la ventana de HieroOCR. Conviene ampliar el PDF
para que los signos se vean grandes en la pantalla: se reconocen mejor. En **macOS**, la
primera vez el sistema pide permiso de *Grabación de pantalla* para HieroOCR (Ajustes del
Sistema → Privacidad y seguridad). En **Linux** se usa `grim` (Wayland), `gnome-screenshot`,
`spectacle`, `scrot` o `import` (ImageMagick), el primero que haya, o la orden de
`HIEROOCR_CAPTURA` (`%s` es el archivo PNG); en Wayland, el botón puede no quedar encima.

En **Android**, el botón **Flotante** pide dos permisos: *Mostrar sobre otras
aplicaciones* (una vez) y el de *enviar o grabar la pantalla* (cada vez que se pone el
botón; mientras está puesto hay una notificación). HieroOCR pasa al fondo y queda el botón
encima del lector de PDF: al tocarlo se fotografía la pantalla, se rodean los jeroglíficos
con el dedo y se buscan en el diccionario; con **Atrás** o al cerrar el diccionario,
HieroOCR vuelve al fondo y reaparece el botón (el documento que estaba abierto sigue
abierto). El botón se arrastra para moverlo y se quita con una pulsación larga o con
**Cerrar** en la notificación.

## Reconstrucción de piezas a partir de fragmentos (`hierorecon`)

`hierorecon` es un segundo programa, con la misma biblioteca, los mismos modelos y el
mismo diccionario y corpus que hieroocr, que **reconstruye virtualmente una pieza
rota** (estela, relieve, papiro, página) a partir de las fotos o escaneos de sus
fragmentos, encajándolos por la **forma de los bordes** y por el **texto**:

```
make hierorecon
hierorecon -o pieza.png trozo1.jpg trozo2.jpg trozo3.jpg ...
```

| Fragmentos (fotos sueltas, girados al azar) | Pieza reconstruida |
|---|---|
| ![Ocho fragmentos de una estela fotografiados sueltos, cada uno girado](docs/capturas/reconstruccion-fragmentos.png) | ![La estela montada con seis de los ocho fragmentos en su sitio y el contorno de cada uno; a la derecha, dos fragmentos que encajan entre sí pero no con el resto](docs/capturas/reconstruccion-pieza.png) |

Deja tres archivos: `pieza.png` (la pieza montada; con `--contornos`, el borde de cada
fragmento en color), `pieza.txt` (informe: qué fragmentos encajan, con qué giro y
posición, cuánto borde comparten, qué dice el texto de cada encaje y el texto de cada
fragmento) y `pieza.mdc` (el texto de la pieza entera, reconocido ya montada).

Cómo encaja:

1. **Silueta** de cada fragmento: la transparencia de un PNG o, en una foto, la
   diferencia con el color del fondo (el de los bordes de la foto, o `--fondo R,G,B`).
2. **Bordes complementarios**: el contorno se remuestrea cada 3 px y se calcula su
   curvatura. Dos fragmentos que encajan tienen un tramo de borde en el que la
   curvatura de uno es la del otro cambiada de signo y recorrida al revés. Para cada
   tramo candidato se calcula el giro y el desplazamiento por mínimos cuadrados y se
   afina (ICP). Un punto de contacto sólo cuenta si las tangentes son opuestas, las
   curvaturas complementarias y el borde no es recto: así no encajan entre sí los
   bordes originales de la pieza (aserrados, labrados o el canto de una página), ni dos
   bordes convexos que se rozan. Los encajes en que un fragmento se monta sobre el
   otro se descartan.
3. **Texto**, con el reconocedor de hieroocr: la dirección de los renglones (perfil de
   proyección), el giro que deja el texto derecho (el que da signos más parecidos al
   modelo, probando los cuatro), el tamaño de los signos y la posición de cada
   renglón. En un encaje, los renglones de los dos fragmentos deben quedar paralelos y
   en la misma rejilla (un renglón que sigue en el otro fragmento, a la misma altura);
   y el último signo de un lado y el primero del otro se puntúan con los bigramas del
   corpus de OpenGlyph. El texto confirma o desmiente un encaje, pero no decide solo:
   renglones paralelos y equidistantes también coinciden desplazados uno. Un
   fragmento cuyo texto no parece fiable (signos de otro tamaño que en los demás) se
   encaja sólo por la forma.
4. **Montaje**: se van uniendo grupos de fragmentos, cada vez la unión con más apoyo,
   es decir, la suma de todos los encajes candidatos que coinciden con esa colocación
   (uno falso rara vez lo confirman los vecinos). Lo dudoso se deja suelto, a la
   derecha, en vez de colocarlo mal. Al final se endereza la pieza con el texto.

Opciones: `--hueco PX` (el hueco que puede quedar entre fragmentos por bordes
mellados; 8), `--sin-texto` (sólo la forma), `--max PX` (tamaño de trabajo; 1600),
`-m`, `-t` y `--sin-corpus` como en hieroocr, `-v` explica cada paso. Las fotos han
de estar **a la misma escala** y ser de la misma cara.

**Pruebas** (`herramientas/reconstruccion/`): `fragmentar.py` rompe una imagen en
fragmentos irregulares, cada uno girado al azar sobre un fondo liso, y puede mellar los
bordes de rotura (`--desgaste PX`); `evaluar.py` compara el informe con la verdad.
Resultados (con texto):

| Prueba | Fragmentos colocados | Encajes correctos |
|---|---|---|
| página de Budge, 6 y 10 fragmentos, roturas limpias | 16 de 16 | 14 de 14 |
| página, 6–10 fragmentos, bordes mellados 4–8 px | 32 de 32 | 28 de 28 |
| estela, 5 fragmentos, roturas limpias | 5 de 5 | 4 de 4 |
| estela, 6–8 fragmentos, bordes mellados 3–6 px | 16 de 22 | 11 de 13 |

Con bordes mellados el giro de cada encaje puede desviarse uno o dos grados, y en una
cadena larga de fragmentos los errores se suman. En la estela, el texto apenas ayuda
(relieve, columnas cortas), y con sólo la forma el resultado es casi el mismo; en la
página resuelve algún caso que la forma sola no. Con fragmentos reales, con material
perdido entre ellos o fotografiados a escalas distintas, hay que esperar más
fragmentos sueltos.

## Descargar

En [Releases](https://github.com/Chusogar/HieroOCR/releases) hay binarios listos:

- **Windows 10/11 (64 bits)**: `HieroOCR-windows-x64.zip`. Se descomprime y se abre
  `hieroocr.exe` con doble clic (interfaz; se le arrastra una imagen o un PDF) o desde
  la consola con las opciones de [Uso](#uso). Lleva SDL2, PDFium (para los PDF; no hace
  falta poppler), los datos, el diccionario y el corpus de OpenGlyph y la fuente, y
  `hierorecon.exe` ([reconstrucción de piezas](#reconstrucción-de-piezas-a-partir-de-fragmentos-hierorecon)).
- **Android 7.0+**: `HieroOCR-android.apk` (ver [Android](#android)); también en
  Google Play, en la prueba interna.
- **macOS 11+**: `HieroOCR-macos.dmg` o `HieroOCR-macos.zip` (universal, sin notarizar).
- **iPhone y iPad (iOS 14+)**: `HieroOCR-ios.ipa`, sin firmar, y
  `HieroOCR-ios-simulador.zip` para el simulador de Xcode (ver
  [macOS, iPhone y iPad](#macos-iphone-y-ipad)).

Las releases se generan con `.github/workflows/release.yml`: al publicar una release
en GitHub (o al subir una etiqueta `v*`, o desde *Actions → Release → Run workflow*
indicando la etiqueta) compila Windows con MinGW-w64 (`windows/compilar.sh`), prueba el `.exe` en un
Windows de GitHub con un PDF, una búsqueda y una captura de la interfaz, compila el
APK y adjunta también los binarios de macOS e iOS que el flujo *Apple* ha dejado en la
rama `apple-ci`, si salen del mismo código. Las notas salen de `.github/notas-release.md`.

**Privacidad:** HieroOCR no recoge ni envía ningún dato; todo se hace en el dispositivo.
Véase la [política de privacidad](PRIVACIDAD.md).

## Compilar

Dependencias: SDL2, SDL2_image, SDL2_ttf, `pkg-config`, un compilador C11 y, para los
PDF, `pdftoppm`.

**Debian / Ubuntu**
```
sudo apt install build-essential pkg-config libsdl2-dev libsdl2-image-dev \
                 libsdl2-ttf-dev poppler-utils fonts-noto-core unicode-data
make
```

**Fedora**: `sudo dnf install SDL2-devel SDL2_image-devel SDL2_ttf-devel poppler-utils google-noto-sans-egyptian-hieroglyphs-fonts`
y descarga `UnicodeData.txt` de unicode.org.

**macOS (Homebrew)**: `brew install sdl2 sdl2_image sdl2_ttf poppler pkg-config`. Descarga
la fuente Noto Sans Egyptian Hieroglyphs y `UnicodeData.txt` y pásalas con `-f` y `-U`
(o déjalas en `datos/`).

**Windows**: desde Linux, `sh windows/compilar.sh` (necesita `gcc-mingw-w64-x86-64`
y `zip`) descarga SDL2 y PDFium, compila `hieroocr.exe` y prepara el ZIP. En Windows
también vale MSYS2/MinGW con `mingw-w64-x86_64-SDL2`, `-SDL2_image`, `-SDL2_ttf` y
`make`. Para los PDF basta con `pdfium.dll` junto al programa (si no está, se usa
`pdftoppm`).

Si la fuente o `UnicodeData.txt` no están en las rutas habituales, el programa los busca
también en el directorio actual y en `datos/`.

## Uso

```
hieroocr [opciones] entrada.(pdf|jpg|png|...|mdc|hieroocr)

  -o FICHERO   escribe el MdC en FICHERO (por defecto, salida estándar;
               en la interfaz, salida.mdc)
  -g           abre la interfaz SDL2
  -r PPP       resolución de rasterizado del PDF (300)
  -p PÁGINAS   páginas del PDF: 71 · 71-92 · 71- (hasta el final) ·
               -10 (desde el principio) · listas: 3,5,7-9
  -f FUENTE    fuente jeroglífica TTF
  -U FICHERO   UnicodeData.txt
  -t CARPETA   plantillas aprendidas (./plantillas)
  -F           sólo plantillas aprendidas (sin la fuente)
  -A           no favorecer los signos frecuentes
  -j PX        radio de unión de trazos (automático)
  -a PX        área mínima de un signo (automática)
  -R           texto de derecha a izquierda (= --sentido der-izq)
  --sentido S  auto (por defecto), izq-der o der-izq
  --columnas   el texto va en columnas
  --renglones  el texto va en renglones horizontales
  --inscripcion  trata la imagen como inscripción, estela, papiro o pared
  --pagina     trata la imagen como página de libro impresa
  --zona X0,Y0,X1,Y1  reconoce sólo ese rectángulo (en píxeles)
  -B           corrige la iluminación desigual (fotos de páginas, sombras)
  --buscar Q   busca en el diccionario de OpenGlyph
  --lectura    añade la lectura de cada renglón (OpenGlyph) al MdC
  --sin-corpus no usa el corpus de OpenGlyph para elegir entre candidatos
  -u           añade ++?+s tras los cuadrados con signos dudosos
  -T UMBRAL    umbral de duda (0.11)
  -m MODELO    modelo entrenado (datos/modelo_fotos.hmod si existe, si no datos/modelo.hmod)
  -D CARPETA   fotos por código Gardiner para --entrenar / --evaluar
  -I CARPETA   signos impresos de una edición, por código, para --entrenar
  -L LISTA     lista de signos de Gardiner (datos/gardiner.tsv)
  --entrenar   entrena el modelo con todos los signos de la lista y lo evalúa
  --evaluar    mide el acierto del modelo con muestras sintéticas nuevas
```

Sin `-p`, un PDF se procesa entero página a página. Con libros largos conviene
indicar el rango que interesa, por ejemplo `-p 71-92` para la transcripción
jeroglífica de Moldenke.

Con varias páginas, el MdC lleva antes de cada una un comentario con su número
**real** en el PDF (`++página 71+s-!`), y cada página termina en `!!`. En la
interfaz, AvPág y RePág recorren solo las páginas del rango, y **S** guarda el MdC
de las que se hayan reconocido en un único fichero. Las páginas fuera del documento se avisan y se
omiten.

## Interfaz

**Al abrir un archivo sólo se muestra la imagen: no se reconoce nada.** Se reconoce lo
que se marque con **Zona** (arrastrando sobre la imagen) o, en ese mismo modo, con
**Toda la página**. **Otra zona** marca una nueva en su lugar y **Quitar zona** deja la
página otra vez sin reconocer. **Exportar MdC** sólo incluye lo reconocido. (En la
terminal, sin `-g`, se sigue reconociendo la página entera.)

| Acción | Tecla / ratón |
|---|---|
| Seleccionar signo | clic izquierdo · Tab / Mayús+Tab |
| Aceptar el candidato *n* | 1 … 5 |
| Escribir el código a mano | Intro, código Gardiner, Intro (Esc cancela) |
| Borrar un signo (mota, número de línea…) | Supr |
| Unir con el signo siguiente (signo partido) | M |
| Reclasificar la página con lo aprendido | R |
| Activar o desactivar el aprendizaje | L |
| Exportar el MdC de todo el documento (con transliteraciones y traducciones) | S · **Exportar MdC** |
| Guardar el proyecto (.hieroocr) | G · **Guardar proyecto** |
| Deshacer / rehacer el último cambio | Ctrl+Z (Cmd+Z) / Ctrl+Y o Ctrl+Mayús+Z · **Deshacer** · **Rehacer** |
| Plantilla de lectura (PDF o HTML) | **Exportar plantilla** → **PDF** o **HTML** |
| Cambiar de página | AvPág / RePág |
| Zoom / mover / ajustar | rueda o + −, arrastrar o flechas, F |
| Abrir otro documento | soltar la imagen, el PDF, el texto MdC o el proyecto sobre la ventana |
| Buscador de OpenGlyph | D |
| Ampliar la selección al signo siguiente | E |
| Buscar la selección en OpenGlyph | B |
| Seleccionar varios signos | Ctrl+clic (añade o quita) · Mayús+clic (tramo del renglón) · botón **Varios** (V) y tocar o arrastrar un rectángulo |
| Elegir el signo en la lista completa de Gardiner | **Escribir código** → **Lista de Gardiner** (secciones A…Aa, forma, tamaño, filtro por código, valor fonético, descripción o subgrupo; los signos salen agrupados por subgrupos) |
| Marcar un signo completo y escribir su código | botón **Marcar signo** (K), arrastrar un rectángulo alrededor del signo y escribir el código (o **Lista de Gardiner**) |
| Rodear signos con el dedo, el lápiz o el ratón y buscarlos | botón **Rodear** y dibujar un círculo o una elipse alrededor |
| Escribir en la página la transliteración y la traducción | tocar una palabra del diccionario con sus signos seleccionados · **Quitar la traducción de la página** |
| Ver el renglón por palabras | botón **Palabras** (W) |
| Leer un texto del corpus de OpenGlyph o un archivo MdC | botón **Textos** |
| Marcar inicios de frase (barra roja) y verbos (círculo rojo) | botón **Frases y verbos** |
| Copiar el renglón o la selección | **Copiar códigos** (MdC) · **Copiar Unicode** (jeroglíficos) |
| Corregir el sentido de un solo renglón | botón **>> / <<** junto a «Renglón n / m» |
| Sentido de lectura (auto · >> · <<) | botón **Sentido** |
| Renglones o columnas (auto · renglones · columnas) | botón **Texto** |
| Reconocer una parte de la imagen o toda la página | botón **Zona** y arrastrar sobre ella, o **Toda la página** · **Otra zona** · **Quitar zona** |
| Salir | Q |

Todas las órdenes tienen también botón: las del documento en la barra superior y las
del signo seleccionado bajo los candidatos, que se aceptan haciendo clic en su casilla.
`hieroocr -g` sin archivo abre la interfaz vacía, lista para soltar uno. Algunas capturas
de esta página son de antes de que **Guardar MdC** pasara a llamarse **Exportar MdC**.

El panel inferior muestra la descripción y el valor fonético del signo seleccionado y
de sus candidatos (por ejemplo `G17 [m]`), sacados de la lista de Wikipedia.

Con **Rodear** se dibuja a mano alzada (dedo, lápiz óptico o ratón) un círculo o una
elipse alrededor de los signos que se quieren buscar; al levantar el dedo se
seleccionan los que han quedado dentro (su centro, o la mayor parte de su caja), en
orden de lectura, y se buscan en el diccionario y el corpus. No hace falta cerrar el
trazo del todo. Si ninguna palabra tiene exactamente esos signos, se muestran las
palabras que hay dentro de lo rodeado (tocar una se queda sólo con sus signos) o, si
tampoco, se busca el tramo seguido más largo que sí aparece. Con dos dedos se sigue
moviendo y ampliando la página. Si dentro del trazo no hay nada reconocido (la página
aún no se ha reconocido, o el círculo cae fuera de la zona), primero se reconoce lo
rodeado, como con **Zona**, y después se buscan sus signos; se puede deshacer.

| | |
|---|---|
| ![Resultados de buscar dos signos rodeados: palabras del diccionario y renglones del corpus donde aparecen](docs/capturas/rodear-resultados.png) | ![Lista de Gardiner al escribir un código: secciones A…Aa y el filtro «G1» con los pájaros G1 a G19](docs/capturas/lista-gardiner.png) |
| Resultados de la búsqueda: diccionario y corpus | **Escribir código → Lista de Gardiner** |

Con **Marcar signo** se arrastra un rectángulo alrededor de un **signo completo** que la
segmentación ha partido en trozos, ha juntado con otro o no ha visto: toda la tinta de
dentro pasa a ser un solo signo (los signos que tenían su centro dentro se unen, y se
recogen los trozos que se habían descartado como motas). Después se abre el campo
**Código Gardiner**, con los candidatos ya calculados para el nuevo signo y el botón
**Lista de Gardiner**; al aceptar, el signo queda corregido (azul) y, con *Aprender*,
se guarda como plantilla. Si el rectángulo cae en una página aún sin reconocer, o
fuera de la zona reconocida, primero se reconoce alrededor del signo (el signo y un
margen, como con **Zona**) y después se marca; se puede deshacer.

![Marcar signo: tres trazos que la segmentación había separado, marcados como un solo signo; sale el campo Código Gardiner y el primer candidato es Z3](docs/capturas/marcar-signo.png)

### Proyectos y exportación

**Guardar proyecto** (en el móvil, **Compartir proyecto**) guarda todo el trabajo en
un solo archivo `.hieroocr`: las páginas (las imágenes, dentro del archivo), los
renglones y columnas, los signos con los códigos corregidos, los borrados y uniones,
la zona elegida, el sentido y las transliteraciones y traducciones escritas en la
página. Se abre como cualquier documento: **Abrir**, soltarlo en la ventana o
`hieroocr -g proyecto.hieroocr`. En el escritorio se guarda junto al MdC
(`proyecto.hieroocr`) o encima del proyecto abierto.

**Exportar MdC** (en el móvil, **Compartir MdC**) escribe el MdC de todas las
páginas; tras cada palabra traducida añade su transliteración y su traducción como
texto de JSesh: `M17-N35*Aa1:I9-+tin+s-+lby, so says+s-…`. También desde la línea de
órdenes: `hieroocr -o texto.mdc proyecto.hieroocr`.

Al tocar una palabra del diccionario con sus signos seleccionados, además de ponerles
esos códigos, se escribe en la propia página, bajo los jeroglíficos (a su derecha si el
texto va en columnas), su transliteración en azul y, debajo, su traducción. Una palabra
nueva sobre los mismos signos sustituye a la anterior, y con un signo de la palabra
seleccionado se puede quitar con **Quitar la traducción de la página**. Las
traducciones se pierden si se vuelve a reconocer la página (Zona, Sentido, Texto),
aunque eso se puede deshacer.

**Idioma:** la interfaz está en castellano, inglés, francés y alemán. La primera vez se
usa el idioma del sistema (o inglés, si no es ninguno de los cuatro). El botón
**Idioma** de la pantalla de inicio, o **Idioma: ES** al final de la barra, pasa al
siguiente idioma y lo recuerda. Las traducciones están en
[`herramientas/idiomas`](herramientas/idiomas/LEEME.md).

**Deshacer** y **Rehacer** (Ctrl+Z y Ctrl+Y o Ctrl+Mayús+Z; Cmd en macOS) recorren los
últimos 40 cambios: códigos escritos o aceptados, signos borrados, unidos o marcados,
traducciones puestas o quitadas, el sentido de un renglón, y también **Zona**, **Otra
zona**, **Quitar zona**, **Sentido** y **Texto**. Al deshacer algo que volvió a
reconocer la página, se reconoce otra vez como estaba y se recuperan los signos y
traducciones de antes. Lo aprendido con *Aprender* (las plantillas guardadas) no se
deshace, y el historial empieza de cero al abrir otro documento.

**Exportar plantilla** (en el móvil, **Compartir plantilla**) pregunta el formato y
escribe, junto al MdC, la plantilla de lectura al estilo de los cuadernos de lectura de
estelas:

- **PDF** (`…-plantilla.pdf`): A4, listo para imprimir. Se dibuja en la propia
  aplicación a 200 ppp, sin pérdida, y con DejaVu Sans (incluida en Windows, macOS,
  iOS y Android), que tiene los caracteres de la transliteración (ꜣ, ꜥ, ḥ, ḫ, ẖ…).
- **HTML** (`…-plantilla.html`): para abrir en el navegador; el texto se puede copiar
  y se imprime o guarda en PDF desde el navegador.

Cada renglón reconocido es un recuadro con **cuatro bandas**:

1. la imagen del renglón, recortada de la zona (con el papel en blanco);
2. la transliteración, palabra a palabra (con el número de renglón);
3. la traducción de cada palabra, justo debajo de la suya;
4. la traducción del renglón entero.

Las bandas 2 y 3 sólo llevan lo que se ha transliterado o traducido en la página
(Diccionario → **Poner en la página**); los signos sin transliterar ni traducir dejan
su casilla en blanco para escribirla a mano. La cuarta banda sale
del corpus de OpenGlyph cuando el renglón se parece mucho (80 % o más) a uno traducido,
con su referencia; si no, queda en blanco para escribirla a mano.

Como en hieroglyphs.ai, bajo el signo hay una **barra de búsqueda** con los signos
seleccionados dibujados: **Buscar** abre el diccionario de OpenGlyph con esa
secuencia, y tocar una palabra de los resultados la aplica a los signos. Con **Varios**,
cada toque añade o quita un signo (o se arrastra un rectángulo sobre varios). Debajo, el
renglón (o la columna) aparece como una fila de **códigos que se pueden tocar**, con
**< >** para pasar de renglón; con **Palabras**, el renglón se divide en las palabras del
diccionario (códigos, transliteración y traducción; los tramos sin palabra, con borde
discontinuo), y tocar una palabra la selecciona para buscarla o corregirla. El panel se
desliza si no cabe en la pantalla.

Colores de los recuadros: **verde** = seguro, **ámbar** = dudoso, **rojo** = muy dudoso,
**azul** = corregido por ti. Las líneas magenta son los subrayados detectados. En las
inscripciones, cada renglón o columna lleva un marco azul claro y una flecha en el
sentido de lectura, y la zona marcada, un marco naranja.

## Android

<img src="android_interfaz.png" alt="HieroOCR en Android: página de Moldenke reconocida, un signo seleccionado con sus cinco candidatos y el MdC del renglón" width="300" align="right">

La misma aplicación (el mismo código C con SDL2) compilada para Android 7.0 o
posterior, con una pequeña actividad Java para lo que sólo se puede hacer con la API
de Android.

- **Abrir**: elige una imagen (JPG, PNG, HEIC, WebP…), un PDF, un texto MdC o un
  proyecto `.hieroocr` del móvil, de la tarjeta o de Drive. La página se muestra sin
  reconocer: **Zona** y arrastrar con el dedo (o **Toda la página**) la reconoce. En un PDF de varias páginas pregunta cuáles reconocer, con la
  misma sintaxis que `-p` (`71-92`, `3,5,7-9`…).
- **Cámara**: abre la aplicación de cámara del sistema; la foto se endereza según su
  EXIF, se reduce a 3600 px y se le corrige la iluminación.
  HieroOCR no pide permiso de cámara: la foto la hace la aplicación de cámara.
- **Compartir MdC**: guarda el MdC de todo el documento, lo copia al portapapeles y
  abre el menú de compartir (correo, Drive, Telegram…) con el texto y el fichero.
- **Compartir proyecto**: guarda el proyecto (`.hieroocr`) y abre el menú de
  compartir para dejarlo en Archivos, Drive, el correo… Con **Abrir** se vuelve a
  cargar.
- Desde otras aplicaciones, **Abrir con** o **Compartir** una imagen o un PDF lo
  lleva a HieroOCR.
- **Diccionario**: el buscador de OpenGlyph, con el teclado del sistema; y al tocar
  un signo, su palabra y la lectura del renglón, como en escritorio.
- El modelo entrenado con fotografías (`make entrenar-fotos`, que no se distribuye)
  se puede cargar eligiendo el archivo `modelo_fotos.hmod` con **Abrir**.

| Acción | Gesto |
|---|---|
| Seleccionar signo | tocarlo |
| Aceptar un candidato | tocar su casilla |
| Reconocer una parte o toda la página | **Zona** y arrastrar · **Toda la página** |
| Rodear signos para buscarlos | **Rodear** y dibujar con el dedo o el lápiz |
| Mover la página | arrastrar con un dedo |
| Ampliar o reducir | pellizcar |
| Escribir el código, borrar, unir, anterior / siguiente | botones bajo los candidatos |
| Deseleccionar / salir | botón Atrás |

El tamaño de letra y de los botones se ajusta a la densidad de la pantalla, y la
interfaz se adapta a vertical y horizontal. Las correcciones se aprenden igual que en
escritorio y se guardan en la memoria de la aplicación.

### Instalar

Cada cambio en `src/` o `android/` compila el APK en GitHub Actions
(*Actions → Android → HieroOCR-apk*). Descarga `HieroOCR.apk` en el móvil y ábrelo;
Android pedirá permitir la instalación de aplicaciones de origen desconocido.


### Google Play

`android/play/` tiene la ficha de la tienda (textos en español e inglés, icono, gráfico,
capturas y política de privacidad) y `android/play/LEEME.md` los pasos para publicarla.
El workflow *Actions → Google Play* compila el `.aab` firmado con la clave de subida
guardada en los secretos del repositorio y lo sube a la pista que elijas.

### Compilar para Android

Hace falta el SDK de Android con el NDK 27 y Java 17 (o Android Studio, abriendo la
carpeta `android/`).

```
sh android/preparar.sh          # descarga SDL2, SDL2_image, SDL2_ttf y copia los datos
cd android
./gradlew assembleRelease       # → app/build/outputs/apk/release/app-release.apk
```

`preparar.sh` descarga las bibliotecas (SDL2 2.32, SDL2_image 2.8 con stb_image,
SDL2_ttf 2.24 con FreeType) en `android/app/jni/` y copia a la aplicación el modelo,
la lista de Gardiner y la fuente Noto. El APK de *release* se firma con la clave de
depuración para poder instalarlo directamente; para publicarlo en una tienda habría que
firmarlo con una clave propia.

El workflow `.github/workflows/android.yml` además instala el APK en un emulador
(Pixel 6, Android 11), abre un PDF y una foto girada, toca un signo y guarda capturas
de pantalla (artefacto *capturas-emulador*).

## macOS, iPhone y iPad

El mismo código C con SDL2, más `src/apple.m` (Objective-C) para lo que necesita
AppKit o UIKit. Los PDF se rasterizan con el motor de PDF del sistema (CoreGraphics),
sin PDFium ni Poppler, y la interfaz se dibuja a la resolución Retina.

**macOS 11 o posterior** (universal: Apple silicon e Intel): `HieroOCR-macos.dmg` o
`HieroOCR-macos.zip`. Arrastra `HieroOCR.app` a Aplicaciones; como no está
notarizada, la primera vez hay que abrirla con clic derecho → *Abrir*. **Abrir**
usa el diálogo de macOS, y también se puede arrastrar un archivo a la ventana o al
icono del Dock. Lanzada desde el Finder trabaja en `Documentos/HieroOCR`; el
ejecutable `HieroOCR.app/Contents/MacOS/HieroOCR` acepta las mismas opciones que en
Linux.

**iOS / iPadOS 14 o posterior**: `HieroOCR-ios.ipa`, **sin firmar**; para instalarla
hay que firmarla con un Apple ID (Sideloadly, AltStore, o compilarla con Xcode; ver
`apple/LEEME-ios.txt`). Funciona como en Android:

- **Abrir** ofrece la Fototeca o Archivos (imagen, PDF —pregunta qué páginas—, texto
  MdC, proyecto `.hieroocr` o un modelo `.hmod`); **Cámara** fotografía la página (pide permiso de cámara).
- **Compartir MdC** y **Compartir proyecto** abren el menú de compartir de iOS; el último MdC y el registro
  quedan además en *Archivos → En mi iPhone → HieroOCR*.
- *Compartir → HieroOCR* desde otras apps abre la imagen o el PDF.
- Los gestos son los de Android; la interfaz respeta la muesca y la barra de inicio.

### Compilar para macOS e iOS

Hace falta un Mac con Xcode y CMake (`brew install cmake`):

```sh
sh apple/preparar.sh         # descarga SDL2, SDL2_image, SDL2_ttf y reúne los datos
sh apple/compilar-macos.sh   # -> apple/HieroOCR-macos.zip y .dmg
sh apple/compilar-ios.sh     # -> apple/HieroOCR-ios.ipa (sin firmar)
sh apple/compilar-ios.sh simulador
```

El `CMakeLists.txt` de la raíz también compila en Linux (`cmake -S . -B build`).
Cada cambio compila y prueba las dos versiones en GitHub Actions (*Actions → Apple*):
la de macOS reconoce `pagina72.pdf` y `foto72.jpg`, y la de iOS se abre en el
simulador de iPhone con la foto y el PDF de prueba.

## Limitaciones

- En relieves y piedra el reconocimiento de cada signo es pobre (ver
  [Inscripciones](#inscripciones-columnas-y-sentido-de-lectura)); en las escenas
  pueden colarse figuras como si fueran texto.
- No distingue las cifras y letras latinas de la página (números de línea, marcas
  marginales): salen como signos y se borran con Supr.
- Los cuadrados complejos (un signo grande junto a una pila de dos pequeños) pueden
  agruparse de forma distinta a como lo haría un editor humano.
- Las lagunas, los signos restituidos y los facsímiles hieráticos no se detectan.
- Fuera de la tipografía de Holzhausen (Budge y ediciones parecidas), sin plantillas
  aprendidas el resultado es un borrador que hay que revisar.
- Las marcas de frases y verbos son una aproximación a partir del diccionario.
- Las traducciones escritas en la página se pierden si se vuelve a reconocer (Zona,
  Sentido, Texto); se conservan en el proyecto y en el MdC exportado.
