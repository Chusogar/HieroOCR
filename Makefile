CC      ?= cc
CFLAGS  ?= -O2 -Wall -Wextra -std=c11
CFLAGS  += -D_DEFAULT_SOURCE $(shell pkg-config --cflags sdl2 SDL2_image SDL2_ttf)
LDLIBS  += $(shell pkg-config --libs sdl2 SDL2_image SDL2_ttf) -lm

SRC = src/main.c src/flotante.c src/app.c src/image.c src/segment.c src/layout.c src/grammar.c src/project.c src/plantilla.c src/idioma.c src/classify.c src/mdc.c src/dict.c src/train.c src/dataset.c src/gui.c
OBJ = $(SRC:.c=.o)

LIBOBJ = $(filter-out src/main.o src/gui.o src/flotante.o,$(OBJ))

all: hieroocr hierorecon

hieroocr: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDLIBS)

# Reconstrucción de piezas a partir de fragmentos (mismos modelos y datos que hieroocr).
hierorecon: src/reconstruir.o $(LIBOBJ)
	$(CC) $(CFLAGS) -o $@ src/reconstruir.o $(LIBOBJ) $(LDLIBS)

src/%.o: src/%.c src/hieroocr.h
	$(CC) $(CFLAGS) -c -o $@ $<

entrenar: hieroocr
	./hieroocr --entrenar -I datos/ediciones/budge

# Modelo con las fotografías de R. Fuentes-Ferrer et al. (EgyptianHieroglyphicText).
DATASET_REPO = https://github.com/rfuentesfe/EgyptianHieroglyphicText
DATASET_DIR  = terceros/EgyptianHieroglyphicText

entrenar-fotos: hieroocr
	test -d $(DATASET_DIR) || git clone --depth 1 $(DATASET_REPO) $(DATASET_DIR)
	./hieroocr --entrenar -I datos/ediciones/budge -D $(DATASET_DIR)/dataset -m datos/modelo_fotos.hmod

clean:
	rm -f $(OBJ) src/reconstruir.o hieroocr hierorecon

.PHONY: all clean entrenar entrenar-fotos
src/idioma.o: src/idiomas_tabla.h
