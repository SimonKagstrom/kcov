#!/usr/bin/env bash

set -euo pipefail

run () {
  DEB_ARCH=$1
  EXTRA_PACKAGES=""
  if [ "$DEB_ARCH" = "ppc64le" ]; then
    DEB_ARCH="ppc64"
  elif [ "$DEB_ARCH" = "armv7" ]; then
    DEB_ARCH="armhf"
  elif [ "$DEB_ARCH" = "aarch64" ]; then
    DEB_ARCH="arm64"
  elif [ "$DEB_ARCH" = "riscv64" ]; then
    DEB_ARCH="riscv64"
  else
    EXTRA_PACKAGES="g++-multilib"
  fi

  # The bash parser needs a recent Go, so the workflow builds it beforehand for
  # the architectures with images where that's not available
  BASH_PARSER_OPTION="-DKCOV_BASH_LINE_PARSER_MODE=ON"
  if [ -e bash-line-parser.prebuilt ]; then
    BASH_PARSER_OPTION="-DKCOV_BASH_LINE_PARSER_PREBUILT=$PWD/bash-line-parser.prebuilt"
  else
    EXTRA_PACKAGES="$EXTRA_PACKAGES golang-go"
  fi

  apt-get update
  apt-mark hold php* google* libobjc* libpq* postgresql* python3-httplib2 samba* >/dev/null
  apt-get upgrade -y
  apt-get install -y binutils-dev libcurl4-openssl-dev libdw-dev libiberty-dev gcc g++ make cmake libssl-dev git python3 $EXTRA_PACKAGES

  export PATH="${PATH}:${HOME}/kcov/bin"
  mkdir build build-tests

  cd build
  cmake -DCMAKE_INSTALL_PREFIX=/usr/local "$BASH_PARSER_OPTION" .. || exit 64
  make || exit 64
  make install || exit 64
  cd ..

  cd build-tests
  cmake ../tests || exit 64
  make || exit 64
  cd ..

  tar czf kcov-"$1".tar.gz /usr/local/bin/kcov* /usr/local/share/doc/kcov/* /usr/local/share/man/man1/kcov.1
  readelf -h /usr/local/bin/kcov
  if [[ -e "kcov-$1.tar.gz" ]]; then
    echo "Built for $1".
  fi

  chmod u+x .github/workflows/test-executable.sh
  kcov --include-pattern=test-executable.sh coverage .github/workflows/test-executable.sh

  local coverage="$(<coverage/test-executable.sh/coverage.json)"
  local percent="${coverage##*percent_covered\": \"}"
  local total_lines="${coverage##*total_lines\": }"
  local covered_lines="${coverage##*covered_lines\": }"
  
  echo -e "Coverage: ${covered_lines%%,*}/${total_lines%%,*} ${percent%%\"*}%"
}

run "$@"
