
## *Building Kcov*

Installing dependencies
=======================
You need development headers and libraries for libstdc++, curl, elfutils
and (optional) binutils and libiberty to build kcov. Note that elfutils is
found in multiple variants, and at least in RH/Centos/Fedora you'll need
elfutils-devel and *not* elfutils-libelf-devel.

FreeBSD
-------

```sh
pkg install binutils cmake elfutils python
```

Alpine
-------

```sh
apk add --update --no-cache curl-dev curl-static libdw openssl-dev zlib-dev elfutils-dev libstdc++-dev
```

Ubuntu / Debian
---------------
Install

```sh
apt-get install binutils-dev build-essential cmake libssl-dev libcurl4-openssl-dev libelf-dev libstdc++-12-dev zlib1g-dev libdw-dev libiberty-dev
```

Fedora / Centos / RHEL
----------------------
Install elfutils-libelf-devel libcurl-devel binutils-devel elfutils-devel

SLES / openSUSE
---------------

```sh
zypper install binutils-devel gcc gcc-c++ make cmake libopenssl-devel libcurl-devel libelf-devel libstdc++-devel zlib-devel libdw-devel
```

Mac OS
--------
Install dependencies:

```sh
brew install zlib bash cmake pkgconfig dwarfutils openssl ninja
```

Mac OS build instructions (see Issue #166 / Issue #357):

Create an empty build dir and do the following steps (adjust openssl path, can also be in /opt):

```sh
  cd <build-dir>
  cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DOPENSSL_ROOT_DIR=$(brew --prefix openssl) <path/to/kcov/source/dir>
  ninja
```

The binary will be `src/Release/kcov`

If the binary needs to be signed, try these instructions:

First get a code signing identity, since debug support is needed to run as non-root:

```sh
codesign -s - --entitlements <path/to/kcov/source/dir>/osx-entitlements.xml -f ./src/Release/kcov
```

Building
========

Create an empty build dir and do the following steps:

```sh
cmake [options] <path/to/kcov/source/dir>
make
make install
```

Useful options include -DCMAKE_INSTALL_PREFIX=<path> (installation prefix),
-DCMAKE_BUILD_TYPE=<type> and -DCMAKE_C_FLAGS=<CFLAGS>.

Basic example:

```sh
    cd /path/to/kcov/source/dir
    mkdir build
    cd build
    cmake ..
    make
    make install
```

More advanced example:

```sh
    cd /path/to/kcov/source/dir
    mkdir build
    cd build
    cmake \
      -DCMAKE_C_FLAGS:STRING="-O3 -march=i686" \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/usr \
      ..
    make -j2 || exit 1
    make install DESTDIR=/tmp/kcov-build || exit 1
```

For further information refer to cmake documentation:
    http://www.cmake.org/cmake/help/cmake-2-8-docs.html.

Parsing bash scripts
--------------------

kcov uses [mvdan.cc/sh](https://github.com/mvdan/sh) to find the executable
lines in bash scripts. As that is written in Go, building it needs Go 1.21 or
later (which fetches the version it needs, unless GOTOOLCHAIN=local is set).
The -DKCOV_BASH_LINE_PARSER_MODE=<mode> option selects if it's used:

* `AUTO` (default): if Go is found and can fetch the dependencies.
* `ON`: fail if it can't be built.
* `OFF`: never. This doesn't need Go.

Without it, kcov uses its older, line-based bash parser, which more often gets
confused by heredocs, quotes and multi-line commands. It can also be selected
at run time with `--configure=bash-use-legacy-parser=1`.

To build without network access, run `go mod vendor` in
`src/engines/bash-line-parser` beforehand, or fill the Go module cache.
Alternatively, build the parser elsewhere (it can be cross-compiled, see
`cmake/BashLineParser.cmake`), and use it with
`-DKCOV_BASH_LINE_PARSER_PREBUILT=<file>`.


Troubleshooting
===============

If you have elfutils installed, but cmake fails to find it, specify elfutils
install prefix explicitly to cmake. Here is an example:

```sh
    cd kcov
    CMAKE_PREFIX_PATH=/opt/elfutils-dir/ \
    cmake .
    make
    make install
```
