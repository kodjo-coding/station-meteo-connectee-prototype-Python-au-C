# =============================================================================
# Station meteo - Makefile pour Raspberry Pi 3 B+ (Raspberry Pi OS Bullseye/Bookworm)
# =============================================================================
# Cibles principales :
#   make            -> binaire 'weather_station' (defaut)
#   make tests      -> 4 binaires test_wind/test_gnss/test_sht30/test_rain
#   make clean      -> nettoyage
#   make install    -> installe le binaire en /usr/local/bin et les pages web
# =============================================================================

CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -Wno-unused-parameter -O2 -std=c11 -D_GNU_SOURCE
LDFLAGS ?= -pthread
INC     := -Isrc

# Bibliotheques externes :
#   libgpiod-dev    : ioctl moderne sur /dev/gpiochip*
#   libsqlite3-dev  : historique
#   libmicrohttpd-dev : serveur HTTP embarque
LIBS_MAIN := -lgpiod -lsqlite3 -lmicrohttpd -lpthread -lm

OBJ_DIR := build
SRC_DIR := src

# --- Sources principales -----------------------------------------------------
SRCS := $(SRC_DIR)/wind.c     $(SRC_DIR)/gnss.c   \
        $(SRC_DIR)/sht30.c    $(SRC_DIR)/rain.c   \
        $(SRC_DIR)/state.c    $(SRC_DIR)/database.c \
        $(SRC_DIR)/webserver.c $(SRC_DIR)/main.c
OBJS := $(SRCS:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)

BIN := weather_station

.PHONY: all tests clean install help
all: $(BIN)

$(BIN): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS_MAIN)
	@echo
	@echo "Binaire pret : ./$(BIN)"
	@echo "Verifier que le dossier ./web/ est bien a cote du binaire."

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) $(INC) -c -o $@ $<

$(OBJ_DIR):
	@mkdir -p $(OBJ_DIR)

# --- Tests par capteur -------------------------------------------------------
tests: test_wind test_gnss test_sht30 test_rain

test_wind: tests/test_wind.c $(SRC_DIR)/wind.c
	$(CC) $(CFLAGS) $(INC) $(LDFLAGS) -o $@ $^ -lgpiod -lpthread -lm

test_gnss: tests/test_gnss.c $(SRC_DIR)/gnss.c
	$(CC) $(CFLAGS) $(INC) $(LDFLAGS) -o $@ $^ -lpthread

test_sht30: tests/test_sht30.c $(SRC_DIR)/sht30.c
	$(CC) $(CFLAGS) $(INC) $(LDFLAGS) -o $@ $^ -lpthread

test_rain: tests/test_rain.c $(SRC_DIR)/rain.c
	$(CC) $(CFLAGS) $(INC) $(LDFLAGS) -o $@ $^ -lgpiod -lpthread -lm

# --- Installation systeme ----------------------------------------------------
PREFIX ?= /usr/local
WEB_INSTALL_DIR ?= /usr/local/share/weather-station/web

install: $(BIN)
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 $(BIN) $(DESTDIR)$(PREFIX)/bin/$(BIN)
	install -d $(DESTDIR)$(WEB_INSTALL_DIR)
	install -m 644 web/index.html web/history.html web/style.css \
	        $(DESTDIR)$(WEB_INSTALL_DIR)/
	install -d $(DESTDIR)/var/lib/weather

clean:
	rm -rf $(OBJ_DIR) $(BIN) test_wind test_gnss test_sht30 test_rain

help:
	@echo "Cibles : all (defaut) | tests | install | clean"
	@echo "Variables utiles :"
	@echo "  CC         compilateur (defaut: gcc)"
	@echo "  CFLAGS     options de compilation"
	@echo "  PREFIX     prefixe d'installation (defaut: /usr/local)"
