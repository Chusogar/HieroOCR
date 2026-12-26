#!/bin/sh
# Graba en un emulador un vídeo del botón flotante (para la declaración del permiso
# FOREGROUND_SERVICE_MEDIA_PROJECTION en Google Play): una página de jeroglíficos
# abierta en Chrome, el botón flotante encima, la foto de la pantalla, rodear los
# signos con el dedo y el diccionario. Lo ejecuta el workflow Android (entrada «video»).
set -x
P=org.hieroocr.app
mkdir -p video
DIR=$(mktemp -d)

# El texto en una página web (Chrome es «la otra aplicación»)
pdftoppm -r 110 -png -singlefile android/pruebas/pagina72.pdf "$DIR/pagina"
cat > "$DIR/index.html" <<'FIN'
<!doctype html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Egyptian text</title><style>body{margin:0;background:#fff}img{width:100%;display:block}</style>
</head><body><img src="pagina.png" alt=""></body></html>
FIN
( cd "$DIR" && python3 -m http.server 8765 >/dev/null 2>&1 & )

adb root; sleep 3
adb install -r apk/HieroOCR-depuracion.apk || exit 1
adb reverse tcp:8765 tcp:8765
adb shell appops set $P SYSTEM_ALERT_WINDOW allow   # «Mostrar sobre otras aplicaciones»
adb shell pm grant $P android.permission.POST_NOTIFICATIONS 2>/dev/null
# Chrome sin las pantallas de bienvenida
echo "chrome --disable-fre --no-default-browser-check --no-first-run --disable-features=SigninPromo" > "$DIR/cl"
adb push "$DIR/cl" /data/local/tmp/chrome-command-line
adb shell chmod 644 /data/local/tmp/chrome-command-line
adb shell am set-debug-app --persistent com.android.chrome

# Toca el primer botón que tenga alguno de estos textos (diálogos del sistema y de Chrome)
tap_text() {
    adb shell uiautomator dump /sdcard/ui.xml >/dev/null 2>&1
    adb shell cat /sdcard/ui.xml > "$DIR/ui.xml"
    xy=$(python3 -I - "$DIR/ui.xml" "$@" <<'PY'
import re, sys
xml = open(sys.argv[1], encoding="utf-8", errors="replace").read()
for t in sys.argv[2:]:
    for m in re.finditer(r'<node [^>]*>', xml):
        n = m.group(0)
        tx = re.search(r' text="([^"]*)"', n); cd = re.search(r' content-desc="([^"]*)"', n)
        if (tx and tx.group(1).lower() == t.lower()) or (cd and cd.group(1).lower() == t.lower()):
            b = list(map(int, re.findall(r'\d+', re.search(r'bounds="([^"]*)"', n).group(1))))
            print((b[0] + b[2]) // 2, (b[1] + b[3]) // 2); sys.exit(0)
PY
)
    [ -n "$xy" ] && adb shell input tap $xy && return 0
    return 1
}

# Primera vez: HieroOCR instala sus datos
adb shell am start -W -n $P/.HieroActivity
sleep 15
adb shell input keyevent HOME

adb shell am start -a android.intent.action.VIEW -d http://localhost:8765/index.html com.android.chrome
sleep 10
for i in 1 2 3 4; do tap_text "Accept & continue" "No thanks" "No, thanks" "Use without an account" "Got it" || break; sleep 3; done
adb exec-out screencap -p > video/0-chrome.png

adb shell screenrecord --bit-rate 6000000 --time-limit 150 /sdcard/flotante.mp4 &
REC=$!
sleep 3

# 1. HieroOCR pone el botón flotante (lo mismo que el botón «Flotante»): Android pide
#    permiso para capturar la pantalla
adb shell am start -a org.hieroocr.app.FLOTANTE -n $P/.HieroActivity
sleep 6
adb exec-out screencap -p > video/1-permiso.png
tap_text "Start now" "Start" "Iniciar ahora" || sleep 2
sleep 6
adb exec-out screencap -p > video/2-boton.png

# 2. Tocar el botón flotante (está en la ventana superpuesta de HieroOCR)
B=$(adb shell dumpsys window windows | python3 -I -c '
import re, sys
txt = sys.stdin.read()
for blk in re.split(r"\n  Window #", txt):
    if "org.hieroocr.app" in blk and "APPLICATION_OVERLAY" in blk:
        m = re.search(r"mFrame=\[(\d+),(\d+)\]\[(\d+),(\d+)\]", blk) or re.search(r"frame=\[(\d+),(\d+)\]\[(\d+),(\d+)\]", blk)
        if m:
            a = list(map(int, m.groups())); print((a[0] + a[2]) // 2, (a[1] + a[3]) // 2); break
')
[ -n "$B" ] || B="962 1640"
echo "Botón flotante en $B"
adb shell input tap $B
sleep 10
adb exec-out screencap -p > video/3-foto.png

# 3. Rodear con el dedo unos jeroglíficos de la foto de la pantalla
W=$(adb shell wm size | grep -o '[0-9]*x[0-9]*' | tail -1)
SW=${W%x*}; SH=${W#*x}
python3 -I -c "
import math
cx, cy, rx, ry = $SW * 0.5, $SH * 0.42, $SW * 0.36, $SH * 0.035
pts = [(cx + rx * math.cos(2 * math.pi * i / 36), cy + ry * math.sin(2 * math.pi * i / 36)) for i in range(37)]
print('DOWN %d %d' % pts[0])
for p in pts[1:]: print('MOVE %d %d' % p)
print('UP %d %d' % pts[-1])
" > "$DIR/circulo.txt"
while read -r a x y; do adb shell input motionevent "$a" "$x" "$y" < /dev/null; done < "$DIR/circulo.txt"
sleep 12
adb exec-out screencap -p > video/4-diccionario.png
adb shell input swipe 540 1700 540 1100 600   # ver más resultados
sleep 5

# 4. Atrás: se cierra el diccionario, HieroOCR vuelve al fondo y reaparece el botón
adb shell input keyevent BACK
sleep 6
adb exec-out screencap -p > video/5-vuelve.png
sleep 3

adb shell pkill -INT screenrecord
sleep 4
wait $REC 2>/dev/null
adb pull /sdcard/flotante.mp4 video/flotante.mp4
adb shell run-as $P cat /data/data/$P/files/registro.txt > video/registro.txt 2>/dev/null
adb logcat -d | grep -iE "hieroocr|FlotanteService|MediaProjection|AndroidRuntime|FATAL" | tail -80
ls -la video
[ -s video/flotante.mp4 ]
