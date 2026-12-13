CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr/local
DESTDIR ?=
BUILD_DIR ?= build
CFLAGS ?= -O2
WARNINGS := -std=c17 -Wall -Wextra -Wpedantic
ifeq ($(BUILD_DIR),build/debug)
DEBUG_CFLAGS := -Og -g3
SANITIZER_CFLAGS ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie
SANITIZER_LDFLAGS ?= -fsanitize=address,undefined -no-pie
endif
PACKAGES := libcurl libxml-2.0 ncursesw
PACKAGE_CPPFLAGS = $(shell $(PKG_CONFIG) --cflags $(PACKAGES))
PACKAGE_LIBS = $(shell $(PKG_CONFIG) --libs $(PACKAGES))
SOURCES := $(wildcard src/*.c)
OBJECTS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SOURCES))
BINARY := $(BUILD_DIR)/wabael
LAYOUT_TEST := $(BUILD_DIR)/test_layout
CACHE_TEST := $(BUILD_DIR)/test_cache
BROWSING_TEST := $(BUILD_DIR)/test_browsing
TEST_OBJECTS := $(addprefix $(BUILD_DIR)/,cache.o page.o render.o html.o url.o utils.o forms.o profile.o config.o search.o storage.o cookies.o home.o http.o)

.PHONY: all clean debug test install uninstall

all: $(BINARY)

$(BINARY): $(OBJECTS)
	$(CC) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $^ $(PACKAGE_LIBS) $(LDLIBS)

$(BUILD_DIR)/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(DEBUG_CFLAGS) $(SANITIZER_CFLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)

debug:
	$(MAKE) BUILD_DIR=build/debug all build/debug/test_layout build/debug/test_cache build/debug/test_browsing

$(LAYOUT_TEST): tests/test_layout.c $(BUILD_DIR)/layout.o $(BUILD_DIR)/utils.o Makefile
	$(CC) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(DEBUG_CFLAGS) $(SANITIZER_CFLAGS) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $(filter-out Makefile,$^) $(LDLIBS)

$(CACHE_TEST): tests/test_cache.c $(TEST_OBJECTS) Makefile
	$(CC) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(DEBUG_CFLAGS) $(SANITIZER_CFLAGS) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $(filter-out Makefile,$^) $(PACKAGE_LIBS) $(LDLIBS)

$(BROWSING_TEST): tests/test_browsing.c $(filter-out $(addprefix $(BUILD_DIR)/,main.o tui.o theme.o),$(OBJECTS)) Makefile
	$(CC) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(DEBUG_CFLAGS) $(SANITIZER_CFLAGS) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $(filter-out Makefile,$^) $(PACKAGE_LIBS) $(LDLIBS)

test: $(BINARY) $(LAYOUT_TEST) $(CACHE_TEST) $(BROWSING_TEST)
	$(LAYOUT_TEST)
	$(CACHE_TEST)
	$(BROWSING_TEST)
	python3 tests/test_cli.py $(BINARY)
	python3 -B tests/test_tui.py $(BINARY)
	python3 -B tests/test_profile.py $(BINARY)
	python3 -B tests/test_web.py $(BINARY)

install: $(BINARY)
	install -Dm755 $(BINARY) "$(DESTDIR)$(PREFIX)/bin/wabael"

uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/wabael"

clean:
	rm -rf build
