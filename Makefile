CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr/local
DESTDIR ?=
BUILD_DIR ?= build
CFLAGS ?= -O2
WARNINGS := -std=c17 -Wall -Wextra -Wpedantic
HARDEN_CFLAGS ?= -fstack-protector-strong -fPIE -D_FORTIFY_SOURCE=2
HARDEN_LDFLAGS ?= -pie -Wl,-z,relro,-z,now,-z,noexecstack
ifeq ($(BUILD_DIR),build/debug)
HARDEN_CFLAGS :=
HARDEN_LDFLAGS :=
DEBUG_CFLAGS := -Og -g3
SANITIZER_CFLAGS ?= -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie
SANITIZER_LDFLAGS ?= -fsanitize=address,undefined -no-pie
endif
PACKAGES := libcurl libxml-2.0 ncursesw
PACKAGE_CPPFLAGS := $(shell $(PKG_CONFIG) --cflags $(PACKAGES))
PACKAGE_LIBS := $(shell $(PKG_CONFIG) --libs $(PACKAGES))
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
	$(CC) $(HARDEN_LDFLAGS) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $^ $(PACKAGE_LIBS) $(LDLIBS)

$(BUILD_DIR)/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(HARDEN_CFLAGS) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(DEBUG_CFLAGS) $(SANITIZER_CFLAGS) -MMD -MP -c $< -o $@

-include $(OBJECTS:.o=.d)

debug:
	$(MAKE) BUILD_DIR=build/debug all build/debug/test_layout build/debug/test_cache build/debug/test_browsing

$(LAYOUT_TEST): tests/test_layout.c $(BUILD_DIR)/layout.o $(BUILD_DIR)/utils.o Makefile
	$(CC) $(HARDEN_CFLAGS) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(DEBUG_CFLAGS) $(SANITIZER_CFLAGS) $(HARDEN_LDFLAGS) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $(filter-out Makefile,$^) $(LDLIBS)

$(CACHE_TEST): tests/test_cache.c $(TEST_OBJECTS) Makefile
	$(CC) $(HARDEN_CFLAGS) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(DEBUG_CFLAGS) $(SANITIZER_CFLAGS) $(HARDEN_LDFLAGS) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $(filter-out Makefile,$^) $(PACKAGE_LIBS) $(LDLIBS)

$(BROWSING_TEST): tests/test_browsing.c $(filter-out $(addprefix $(BUILD_DIR)/,main.o tui.o theme.o),$(OBJECTS)) Makefile
	$(CC) $(HARDEN_CFLAGS) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(DEBUG_CFLAGS) $(SANITIZER_CFLAGS) $(HARDEN_LDFLAGS) $(LDFLAGS) $(SANITIZER_LDFLAGS) -o $@ $(filter-out Makefile,$^) $(PACKAGE_LIBS) $(LDLIBS)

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
	install -Dm644 docs/wabael.1 "$(DESTDIR)$(PREFIX)/share/man/man1/wabael.1"

uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/wabael"
	rm -f "$(DESTDIR)$(PREFIX)/share/man/man1/wabael.1"

clean:
	rm -rf build

.PHONY: analyze sanitize stress-test benchmark fuzz fuzz-smoke
analyze:
	@command -v gcc >/dev/null || { echo "make analyze requires GCC with -fanalyzer"; exit 1; }
	@mkdir -p build/analysis
	@set -e; for file in $(SOURCES); do \
		gcc $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(WARNINGS) -O0 -fanalyzer \
			-Wformat=2 -Wshadow -Wconversion -Wsign-conversion -c "$$file" \
			-o "build/analysis/$$(basename "$$file" .c).o"; \
	done

sanitize: debug
	ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 $(MAKE) BUILD_DIR=build/debug test

$(BUILD_DIR)/measure: tests/measure.c $(TEST_OBJECTS) $(BUILD_DIR)/layout.o Makefile
	$(CC) $(HARDEN_CFLAGS) $(CPPFLAGS) -Iinclude $(PACKAGE_CPPFLAGS) $(CFLAGS) $(WARNINGS) $(HARDEN_LDFLAGS) $(LDFLAGS) -o $@ $(filter-out Makefile,$^) $(PACKAGE_LIBS) $(LDLIBS)

benchmark: $(BINARY) $(BUILD_DIR)/measure
	python3 -B tests/benchmark.py $(BINARY) $(BUILD_DIR)/measure

stress-test: $(BINARY)
	python3 -B tests/stress.py $(BINARY)

# Generate valid inputs from fixed grammars and check functional properties.
FUZZ_SECONDS ?= 60
fuzz: debug
	ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 python3 -B tests/generated.py build/debug/wabael $(FUZZ_SECONDS)

fuzz-smoke:
	$(MAKE) FUZZ_SECONDS=2 fuzz
