#!/bin/bash
# evaluar.sh LIBRO.pdf CARPETA NOMBRE [opciones de hieroocr...]: reconoce las páginas reservadas
# (65, 70, 75...: nº % 5 == 0) y exporta sus signos en CARPETA/ev/NOMBRE para puntuar.py.
# BIN = el ejecutable (por defecto ./hieroocr, en la raíz del repositorio).
LIBRO=$1; B=$2; shift 2
n=$1; shift
mkdir -p $B/ev/$n
P1=$(seq 65 10 394 | paste -sd,); P2=$(seq 70 10 394 | paste -sd,)
HIEROOCR_EXPORTAR_SIGNOS=$B/ev/$n ${BIN:-./hieroocr} --sentido izq-der -p $P1 -o $B/ev/$n/a.mdc "$@" "$LIBRO" > $B/ev/$n/a.log 2>&1 &
HIEROOCR_EXPORTAR_SIGNOS=$B/ev/$n ${BIN:-./hieroocr} --sentido izq-der -p $P2 -o $B/ev/$n/b.mdc "$@" "$LIBRO" > $B/ev/$n/b.log 2>&1 &
wait
