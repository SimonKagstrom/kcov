#!/usr/bin/env bash

cd "$(dirname "$0")" || exit 1

"$PWD"/short-test.sh
"$PWD"/sh-shebang.sh
