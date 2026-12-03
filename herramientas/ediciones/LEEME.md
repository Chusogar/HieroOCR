# Entrenar hieroocr con una edición impresa

Herramientas con las que se sacaron los signos de `datos/ediciones/budge/` del libro de
Budge (*An Egyptian Reading Book*, 1896). Necesitan Python 3 con numpy, Pillow y
scikit-learn. Véase la sección «Entrenamiento con una edición impresa» del README.

```
# 1. reconocer las páginas y exportar cada signo
mkdir exp && HIEROOCR_EXPORTAR_SIGNOS=exp ./hieroocr --sentido izq-der -p 63-394 -o /dev/null libro.pdf
pdftotext -f 63 -l 394 -bbox libro.pdf palabras.html      # para quitar las letras
# 2. rasgos y racimos
python3 cargar.py exp w/todo
python3 agrupar.py w/todo 1500 palabras.html
# 3. láminas para revisar (y ampliaciones por código o por racimos)
python3 mosaico.py w/todo w/laminas
python3 zoom.py w/todo w/g17.png G17
# 4. con las correcciones (racimo código | racimo x), recortes y conjunto de prueba
python3 etiquetar.py w/todo revision_budge.txt w/et 6
./hieroocr --entrenar -I w/et/entreno -m modelo.hmod
# 5. medir en las páginas reservadas
BIN=./hieroocr ./evaluar.sh libro.pdf w nuevo -m modelo.hmod
python3 puntuar.py w/et/prueba.tsv w/ev/nuevo
```

`revision_budge.txt` sólo vale con los racimos de esa ejecución (los números de racimo
dependen de la versión de scikit-learn).
