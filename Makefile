# Build with MSYS2 (UCRT64 shell):   make          -> build/filemanager.exe
#                                     make test     -> runs the core tests
#                                     make test-gui -> drives the real window and dialogs from code
#                                     make run      -> builds and starts the app
#                                     make dist     -> build/dist with the .exe and every DLL it needs

CC      ?= gcc
CFLAGS  ?= -O2
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter
GTK_CFLAGS := $(shell pkg-config --cflags gtk4)
GTK_LIBS   := $(shell pkg-config --libs gtk4)
GIO_CFLAGS := $(shell pkg-config --cflags gio-2.0)
GIO_LIBS   := $(shell pkg-config --libs gio-2.0)

CORE := src/util.c src/ds.c src/fsops.c src/recyclebin.c src/scan.c src/history.c \
        src/strsearch.c src/huffman.c src/textdiff.c
UI   := src/window.c src/dialogs.c src/item.c src/theme.c
HEADERS := $(wildcard src/*.h)

APP  := build/filemanager.exe
TEST := build/test_core.exe

ifeq ($(OS),Windows_NT)
  # -mwindows: no black console window behind the app
  APP_LDFLAGS := -mwindows
endif

all: $(APP)

$(APP): src/main.c $(CORE) $(UI) $(HEADERS) | build
	$(CC) $(CFLAGS) $(GTK_CFLAGS) -o $@ src/main.c $(CORE) $(UI) $(GTK_LIBS) $(APP_LDFLAGS)

GUI_TEST := build/test_gui.exe
$(GUI_TEST): $(CORE) $(UI) tests/test_gui.c $(HEADERS) | build
	$(CC) $(CFLAGS) $(GTK_CFLAGS) -o $@ $(CORE) $(UI) tests/test_gui.c $(GTK_LIBS)

$(TEST): $(CORE) tests/test_core.c $(HEADERS) | build
	$(CC) $(CFLAGS) $(GIO_CFLAGS) -o $@ $(CORE) tests/test_core.c $(GIO_LIBS)

build:
	mkdir -p build

test: $(TEST)
	./$(TEST)

test-gui: $(GUI_TEST)
	./$(GUI_TEST)

run: $(APP)
	./$(APP)

# Copies the .exe with all the DLLs it loads, so it runs on a PC without MSYS2.
dist: $(APP)
	rm -rf build/dist && mkdir -p build/dist
	cp $(APP) build/dist/
	mkdir -p build/dist/share/glib-2.0/schemas
	cp /ucrt64/share/glib-2.0/schemas/gschemas.compiled build/dist/share/glib-2.0/schemas/
	cp -r /ucrt64/share/icons build/dist/share/
	mkdir -p build/dist/lib build/dist/etc
	cp -r /ucrt64/lib/gdk-pixbuf-2.0 build/dist/lib/
	cp -r /ucrt64/etc/fonts build/dist/etc/
	sh tools/copy-dlls.sh build/dist $(APP) build/dist/lib/gdk-pixbuf-2.0/*/loaders/*.dll

clean:
	rm -rf build

.PHONY: all test test-gui run dist clean
