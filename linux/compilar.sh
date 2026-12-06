#!/bin/sh
# Compila HieroOCR para Linux (x86_64) y lo empaqueta de dos formas, con SDL2,
# SDL2_image, SDL2_ttf y PDFium dentro, los datos y las fuentes:
#   HieroOCR-linux-x86_64.AppImage   un solo archivo: chmod +x y ejecutar
#   HieroOCR-linux-x86_64.tar.gz     la misma carpeta, sin AppImage: ./hieroocr
# Necesita: libsdl2-dev libsdl2-image-dev libsdl2-ttf-dev pkg-config, curl.
#   sh linux/compilar.sh             # -> linux/HieroOCR-linux-x86_64.{AppImage,tar.gz}
set -e
cd "$(dirname "$0")"
RAIZ=..
DEP=dep
mkdir -p "$DEP"
baja() { [ -f "$DEP/$2" ] || curl -fsSL -o "$DEP/$2" "$1"; }
baja https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage linuxdeploy
baja https://github.com/bblanchon/pdfium-binaries/releases/latest/download/pdfium-linux-x64.tgz pdfium.tgz
chmod +x "$DEP/linuxdeploy"
mkdir -p "$DEP/pdfium" && tar xzf "$DEP/pdfium.tgz" -C "$DEP/pdfium"

echo "Compilando..."
make -C "$RAIZ" clean > /dev/null
make -C "$RAIZ" -j"$(nproc)" CFLAGS="-O2 -Wall -Wextra -std=c11" hieroocr hierorecon

APP=AppDir
rm -rf "$APP" && mkdir -p "$APP/usr/bin/datos" "$APP/usr/bin/licencias"
B="$APP/usr/bin"
cp "$RAIZ"/datos/modelo.hmod "$RAIZ"/datos/gardiner.tsv "$RAIZ"/datos/openglyph_*.tsv \
   "$RAIZ"/datos/mdc_fonetico.tsv "$B/datos/"
FUENTE=NotoSansEgyptianHieroglyphs-Regular.ttf
if [ -f "$RAIZ/android/app/src/main/assets/datos/$FUENTE" ]; then
    cp "$RAIZ/android/app/src/main/assets/datos/$FUENTE" "$B/datos/"
else
    curl -fsSL -o "$B/datos/$FUENTE" \
        "https://raw.githubusercontent.com/notofonts/notofonts.github.io/main/fonts/NotoSansEgyptianHieroglyphs/hinted/ttf/$FUENTE"
fi
if [ -f /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf ]; then
    cp /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf "$B/datos/"
else
    baja https://github.com/dejavu-fonts/dejavu-fonts/releases/download/version_2_37/dejavu-fonts-ttf-2.37.zip dejavu.zip
    unzip -q -o -j "$DEP/dejavu.zip" dejavu-fonts-ttf-2.37/ttf/DejaVuSans.ttf -d "$B/datos"
fi
cp "$DEP/pdfium/lib/libpdfium.so" "$B/"
cp "$DEP/pdfium/LICENSE" "$B/licencias/pdfium-binaries.txt"
cp "$DEP/pdfium/licenses/pdfium.txt" "$B/licencias/pdfium.txt"
cp "$RAIZ/OpenGlyph/licenses/LICENSE.txt" "$B/licencias/OpenGlyph.txt"
cp "$RAIZ/OpenGlyph/licenses/COPYING.LIB" "$B/licencias/OpenGlyph-LGPL.txt"
[ -f /usr/share/doc/fonts-dejavu-core/copyright ] && cp /usr/share/doc/fonts-dejavu-core/copyright "$B/licencias/DejaVu.txt"
cp LEEME.txt "$B/"

cat > hieroocr.desktop <<'FIN'
[Desktop Entry]
Type=Application
Name=HieroOCR
Comment=OCR de jeroglíficos egipcios con salida en Manuel de Codage
Exec=hieroocr -g %f
Icon=hieroocr
Categories=Education;Graphics;
MimeType=application/pdf;image/png;image/jpeg;
Terminal=false
FIN
cp "$RAIZ/android/play/icono-512.png" hieroocr.png
# Sin argumentos el AppImage abre la interfaz; con ellos, la línea de órdenes.
# «hierorecon» como primer argumento ejecuta el reconstructor.
cat > AppRun <<'FIN'
#!/bin/sh
AQUI="$(dirname "$(readlink -f "$0")")"
export LD_LIBRARY_PATH="$AQUI/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
if [ "$1" = hierorecon ]; then shift; exec "$AQUI/usr/bin/hierorecon" "$@"; fi
[ $# -eq 0 ] && exec "$AQUI/usr/bin/hieroocr" -g
exec "$AQUI/usr/bin/hieroocr" "$@"
FIN
chmod +x AppRun

export APPIMAGE_EXTRACT_AND_RUN=1 NO_STRIP=1
"$DEP/linuxdeploy" --appdir "$APP" -e "$RAIZ/hieroocr" -e "$RAIZ/hierorecon" \
    -d hieroocr.desktop -i hieroocr.png --custom-apprun AppRun \
    --exclude-library 'libpdfium*'
# Lanzadores para la carpeta del tar.gz
printf '#!/bin/sh\nexec "$(dirname "$(readlink -f "$0")")/AppRun" "$@"\n' > "$APP/hieroocr"
printf '#!/bin/sh\nexec "$(dirname "$(readlink -f "$0")")/AppRun" hierorecon "$@"\n' > "$APP/hierorecon"
chmod +x "$APP/hieroocr" "$APP/hierorecon"

rm -f HieroOCR-linux-x86_64.AppImage HieroOCR-linux-x86_64.tar.gz
"$DEP/linuxdeploy" --appdir "$APP" --output appimage
mv HieroOCR*-x86_64.AppImage HieroOCR-linux-x86_64.AppImage
rm -rf HieroOCR && cp -a "$APP" HieroOCR && rm -f HieroOCR/.DirIcon
tar czf HieroOCR-linux-x86_64.tar.gz HieroOCR && rm -rf HieroOCR
make -C "$RAIZ" clean > /dev/null
ls -la HieroOCR-linux-x86_64.AppImage HieroOCR-linux-x86_64.tar.gz
