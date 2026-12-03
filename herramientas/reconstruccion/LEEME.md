# Pruebas de hierorecon

Necesitan Python 3 con numpy, Pillow y scipy.

```
# romper una imagen en 8 fragmentos girados, con los bordes de rotura mellados hasta 4 px
python3 fragmentar.py estela.jpg prueba -n 8 --semilla 1 --desgaste 4
# reconstruir
../../hierorecon --contornos -o prueba/pieza.png prueba/fragmento_*.jpg
# comparar con la verdad: fragmentos colocados, parejas bien situadas y cada encaje
python3 evaluar.py prueba/verdad.json prueba/pieza.txt
```

`fragmentar.py` reparte la imagen en regiones de Voronoi con las distancias alteradas
por ruido (bordes irregulares, como una rotura), gira cada fragmento al azar y lo pone
sobre un fondo liso con algo de ruido, como una foto sobre una mesa. Con `--desgaste`
se pierde una franja irregular de cada borde de rotura (no del borde original).
