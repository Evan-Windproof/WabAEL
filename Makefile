CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr/local
DESTDIR ?=
BUILD_DIR ?= build
CFLAGS ?= -O2
PACKAGES := libcurl libxml-2.0
PACKAGE_CPPFLAGS = $(shell $(PKG_CONFIG) --cflags $(PACKAGES))
PACKAGE_LIBS = $(shell $(PKG_CONFIG) --libs $(PACKAGES))
SOURCES := $(wildcard src/*.c)
OBJECTS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SOURCES))
BINARY := $(BUILD_DIR)/wabael

.PHONY: all clean debug test install uninstall

all: $(BINARY)

$(BINARY): $(OBJECTS)
	$(CC) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $^ $(PACKAGE_LIBS) $(LDLIBS)

$(BUILD_DIR)/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) -std=c17 -Wall -Wextra -Wpedantic $(SANITIZER_CFLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)

debug:
	$(MAKE) BUILD_DIR=build/debug CFLAGS='$(CFLAGS) -Og -g3' SANITIZER_CFLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie' SANITIZER_LDFLAGS='-fsanitize=address,undefined -no-pie'

test: $(BINARY)
	python3 tests/test_cli.py $(BINARY)

install: $(BINARY)
	install -Dm755 $(BINARY) "$(DESTDIR)$(PREFIX)/bin/wabael"

uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/wabael"

clean:
	rm -rf build
