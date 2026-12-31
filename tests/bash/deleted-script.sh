#!/usr/bin/env bash

# kcov can only read these after they are gone
for i in 1 2 3; do
  tmp=$(mktemp)
  echo 'rm -f "$BASH_SOURCE"; arr=()' > "$tmp"
  . "$tmp"
done
. "$(dirname "$0")/syntax/simple-commands.sh"
