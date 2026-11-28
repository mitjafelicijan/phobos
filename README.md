# phobos

Static Lua 5.5 runtime with built-in modules for JSON, CSV, XML, TOML, YAML, tar, files, processes, system info, HTTP, crypto and more.

Run `./phobos -man` for the manual.

## Requirements

Supported: Linux (builds a static binary) and macOS on Apple Silicon (builds a dynamic binary).

**Both platforms**

- C99 compiler. Default is `clang`. Use `make CC=gcc` to change it on Linux.
- GNU `make` and `pkg-config`

Lua 5.5.1 is built from `vendor/` by the Makefile.

### Linux

The binary links with `-static`, so each library needs its `.a` file:

- glibc: `libc.a`, `libm.a`, `libdl.a`, `libpthread.a`
- `libstdc++.a` (libxml2's ICU dependency is C++)
- Dev headers and static libraries for libcurl, libxml2 and OpenSSL 3 (libcrypto)

To list every library the build needs:

```sh
pkg-config --static --libs libcurl libxml-2.0 libcrypto
```

Install a static `.a` for each `-l` name it prints.

**Void Linux**

```sh
sudo xbps-install -S clang make pkg-config glibc-devel libcurl-devel openssl-devel zlib-devel zstd-devel libxml2-devel icu-devel liblzma-devel gcc-libs
```

For a missing `-l` library, search with `xbps-query -Rs <name>` and install its `-devel` package.

**Runtime**

- HTTPS needs `/etc/ssl/certs/ca-certificates.crt`.
- User and group lookups (`sys.user`, `sys.getuser`, `sys.groups`) use NSS. They need the target system's glibc to match the build's.

### macOS (Apple Silicon)

Install the Xcode command line tools and Homebrew packages:

```sh
xcode-select --install
brew install curl libxml2 openssl@3 pkg-config
```

Homebrew keeps these packages out of the default search path, so point `pkg-config` at them:

```sh
export PKG_CONFIG_PATH="$(brew --prefix)/opt/curl/lib/pkgconfig:$(brew --prefix)/opt/libxml2/lib/pkgconfig:$(brew --prefix)/opt/openssl@3/lib/pkgconfig"
```

A macOS binary loads the Homebrew libraries at run time. To run it on another Mac, install the same packages there or bundle the libraries with a tool such as `dylibbundler`.

## Building

```sh
make
```

Builds everything and links `./phobos`. Run `make help` to list the targets.

The Makefile uses [makext](https://github.com/mitjafelicijan/makext), vendored in `vendor/makext`.

Check the result:

- Linux: `ldd phobos` should print `not a dynamic executable`.
- macOS: `otool -L phobos` lists the system and Homebrew libraries.

On Linux, glibc warnings about functions such as `getpwuid` and `dlopen` in static builds are expected.

After changing `LDFLAGS` or the libcurl flags, run `rm -f phobos && make`.

Install with `make install`, which copies `phobos` to `/usr/local/bin`. Use `make install PREFIX=/opt/phobos` to change the location, or `make install DESTDIR=/tmp/stage` to stage it.

Clean with `make clean`.

## Running scripts directly

Start a script with a shebang line, make it executable, and keep `phobos` on `PATH`:

```sh
#!/usr/bin/env phobos
print("hello", arg[1])
```

```sh
chmod +x script.lua
./script.lua world
```

Script arguments are in the global `arg` table. See `examples/shebang.lua`.

## Signals

On Ctrl+C or SIGTERM, phobos stops the running Lua code with an error, so cleanup such as `fs.with_tmpdir` runs. A second signal exits at once. See `examples/signal.lua`.

## Examples

Run the scripts in `examples/` from the repository root, for example `./phobos examples/json.lua`. Start with `examples/hello.lua`.

## Replacing shell tools

| Shell | phobos |
| --- | --- |
| `while read line; do ...; done < file` | `for line in fs.lines(file) do ... end` |
| `sleep 2` | `sys.sleep(2)` |
| `jq '.items[].name'` | `json.query(data, ".items[].name")` |
| `cmd1 & cmd2 & wait` | `proc.parallel({ ... }, { max = 4 })` |

## Troubleshooting

- `libcurl not found` or `cannot find -lcurl`: install libcurl dev files. On macOS, check `PKG_CONFIG_PATH`.
- `cannot find -l<name>`: a library from the `pkg-config` output is missing its `.a` file (Linux) or its package (macOS).
- `cannot find -lc` or `crt1.o` missing: install glibc static libs.
- `file phobos` says dynamically linked on Linux: run `rm -f phobos && make`.

## Credits

- CSV: [solomonxie/lua-csv-parser](https://github.com/solomonxie/lua-csv-parser)
- Tar: [rxi/microtar](https://github.com/rxi/microtar), vendored in `vendor/microtar`
- JSON: [rxi/json.lua](https://github.com/rxi/json.lua)
- TOML: [cktan/tomlc99](https://github.com/cktan/tomlc99) (MIT), vendored in `vendor/tomlc99`
- YAML: [yaml/libyaml](https://github.com/yaml/libyaml) (MIT), vendored in `vendor/libyaml`

## License

BSD 2-Clause. See `LICENSE`. Vendored libraries in `vendor/` keep their own licenses.
