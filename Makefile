# Metadata

MEX_DESCRIPTION := Static Lua 5.5 runtime with built-in modules. Build with make, then run ./phobos -man for the manual.
MEX_LICENSE     := BSD 2-Clause. See LICENSE.

# Tools and paths

CC         := clang
MEX_ASSURE := $(CC) make pkg-config
LUA        := lua-5.5.1
BINARY     := phobos
PREFIX     ?= /usr/local
BINDIR     ?= $(PREFIX)/bin

include makext.mk

# Platform

ifeq ($(MEX_OS),macos)
    PLATFORM_CFLAGS := -D_DARWIN_C_SOURCE
    PKG_STATIC      :=
    STATIC          :=
    STDCXX          := -lc++
    LUA_LDFLAGS     :=
else ifeq ($(MEX_OS),linux)
    PKG_STATIC      := --static
    STATIC          := -static
    STDCXX          := -lstdc++
    LUA_LDFLAGS     := -static
else
    $(error Unsupported operating system: $(MEX_OS))
endif

JOBS := $(shell getconf _NPROCESSORS_ONLN)

# Dependencies

PKGS       := libcurl libxml-2.0 libcrypto
PKG_CFLAGS := $(shell pkg-config $(PKG_STATIC) --cflags $(PKGS))
PKG_LIBS   := $(shell pkg-config $(PKG_STATIC) --libs $(PKGS))

# Compiler and linker flags

INCLUDES := -I./vendor/$(LUA)/src -I./vendor/microtar/src -I./vendor/tomlc99/src -I./vendor/libyaml/include -I./vendor/libyaml/src
CFLAGS   := -std=c99 -DHAVE_CONFIG_H=1 $(PLATFORM_CFLAGS) $(INCLUDES) $(PKG_CFLAGS)
LDFLAGS  := -L./vendor/$(LUA)/src -llua -lm $(PKG_LIBS) $(STDCXX)

# Sources

STDLIB_FILES   := $(wildcard stdlib/*.lua)
STDLIB_HEADERS := $(STDLIB_FILES:.lua=.h)

SOURCES := \
	main.c proc.c fs.c tar.c sys.c http.c xml.c toml.c datetime.c yaml.c \
	crypto.c codec.c interrupt.c \
	vendor/microtar/src/microtar.c \
	vendor/tomlc99/src/toml.c \
	vendor/libyaml/src/api.c vendor/libyaml/src/reader.c vendor/libyaml/src/scanner.c \
	vendor/libyaml/src/parser.c vendor/libyaml/src/loader.c vendor/libyaml/src/writer.c \
	vendor/libyaml/src/emitter.c vendor/libyaml/src/dumper.c

# Targets

.PHONY: all help lua install clean

help: .help # Show this help

all: .assure lua hexdump $(STDLIB_HEADERS) $(BINARY) # Build phobos

%.h: %.lua
	./hexdump $< $(@:stdlib/%.h=%) > $@

man.h: man.txt hexdump
	./hexdump $< man > $@

$(BINARY): $(SOURCES) man.h $(STDLIB_HEADERS)
	$(CC) $(CFLAGS) $(SOURCES) -o $(BINARY) $(STATIC) $(LDFLAGS)

hexdump: hexdump.c
	$(CC) -std=c99 -o hexdump hexdump.c # Build the embedding tool

lua: # Build the vendored Lua 5.5.1 library
	cd vendor/$(LUA) && make generic MYCFLAGS="-DLUA_USE_POSIX" MYLDFLAGS="$(LUA_LDFLAGS)" -j$(JOBS)

install: $(BINARY) # Install phobos to BINDIR (default /usr/local/bin)
	install -d $(DESTDIR)$(BINDIR)
	install -m 755 $(BINARY) $(DESTDIR)$(BINDIR)/$(BINARY)

clean: # Remove build outputs
	rm -f $(BINARY) hexdump man.h $(STDLIB_HEADERS)
	cd vendor/$(LUA) && make clean
