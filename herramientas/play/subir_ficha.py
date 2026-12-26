#!/usr/bin/env python3
"""
Sube la ficha de Google Play de HieroOCR con la API de publicación de Google Play
(la misma cuenta de servicio que sube las versiones):

  - android/play/<idioma>/title.txt, short_description.txt, full_description.txt
    para cada carpeta de idioma (es-ES, en-US, fr-FR, de-DE)
  - android/play/icono-512.png, grafico-destacado.png y capturas/*.png en el idioma
    predeterminado (las traducciones usan los del idioma predeterminado)

  PLAY_SERVICE_ACCOUNT_JSON='{...}' python3 herramientas/play/subir_ficha.py

Lo ejecuta el workflow «Ficha de Google Play» (.github/workflows/ficha-play.yml).
"""
import glob
import json
import os
import sys

from google.oauth2 import service_account
from googleapiclient.discovery import build
from googleapiclient.http import MediaFileUpload

PAQUETE = "org.hieroocr.app"
PLAY = "android/play"


def leer(p):
    with open(p, encoding="utf-8") as f:
        return f.read().strip()


def main():
    info = json.loads(os.environ["PLAY_SERVICE_ACCOUNT_JSON"])
    cred = service_account.Credentials.from_service_account_info(
        info, scopes=["https://www.googleapis.com/auth/androidpublisher"])
    api = build("androidpublisher", "v3", credentials=cred, cache_discovery=False)
    edits = api.edits()
    edit = edits.insert(packageName=PAQUETE, body={}).execute()["id"]
    detalles = edits.details().get(packageName=PAQUETE, editId=edit).execute()
    defecto = detalles.get("defaultLanguage", "es-ES")
    print("Idioma predeterminado:", defecto)

    idiomas = sorted(os.path.basename(d) for d in glob.glob(PLAY + "/??-??") if os.path.isdir(d))
    for lang in idiomas:
        body = {
            "language": lang,
            "title": leer(f"{PLAY}/{lang}/title.txt"),
            "shortDescription": leer(f"{PLAY}/{lang}/short_description.txt"),
            "fullDescription": leer(f"{PLAY}/{lang}/full_description.txt"),
        }
        assert len(body["title"]) <= 30 and len(body["shortDescription"]) <= 80 \
            and len(body["fullDescription"]) <= 4000, lang
        edits.listings().update(packageName=PAQUETE, editId=edit, language=lang, body=body).execute()
        print("Ficha:", lang)

    imagenes = [("icon", [f"{PLAY}/icono-512.png"]),
                ("featureGraphic", [f"{PLAY}/grafico-destacado.png"]),
                ("phoneScreenshots", sorted(glob.glob(f"{PLAY}/capturas/*.png")))]
    for tipo, archivos in imagenes:
        edits.images().deleteall(packageName=PAQUETE, editId=edit, language=defecto, imageType=tipo).execute()
        for a in archivos:
            edits.images().upload(packageName=PAQUETE, editId=edit, language=defecto, imageType=tipo,
                                  media_body=MediaFileUpload(a, mimetype="image/png")).execute()
            print("Imagen:", tipo, a)

    edits.commit(packageName=PAQUETE, editId=edit, changesNotSentForReview=False).execute()
    print("Ficha publicada.")


if __name__ == "__main__":
    try:
        main()
    except Exception as e:   # que el error de la API se vea entero en el registro
        print("Error:", e, file=sys.stderr)
        raise
