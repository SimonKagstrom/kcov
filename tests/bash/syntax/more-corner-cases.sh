#!/usr/bin/env bash
# Every command in this file is executed. The bash_syntax tests check that
# the lines kcov considers code are exactly the lines bash reports.
#
# Cases found by comparing with the line numbers bash itself assigns to the
# commands of about 25000 scripts.

# With nested for ((, bash reports all on the line of the last one
for ((i = 0; i < 1; i++)); do
  echo outer
  for ((j = 0; j < 1; j++)); do
    echo inner
  done
done
for ((i = 0; i < 1; i++)); do
  x=$(for ((j = 0; j < 1; j++)); do
    echo inner
  done)
done
for \
  ((i = 0; i < 1; i++)); do echo; done

# The token after "sort" is a newline, which makes bash read the heredoc
cat <<EOF | sort
one
two
EOF
cat <<EOF | cat # comment
one
EOF
{ cat <<EOF; } | cat
one
EOF
cat <<A - <<B | cat
one
A
two
B

# Backslash-newlines directly after a word belong to it
x=1\

y="a"\
"b"
echo\
 joined
export\
 z=1
for i\
  in 1; do echo; done
case\
  a in a) echo ;; esac
[[ a ]]\

>/dev/null\
  echo redirected

# Parsers tend to join these with the next command
\. /dev/null
if [ $# -lt 200 ]
then
  echo "special parameter in test"
fi
x=1 y=2
echo >&2 "redirection in the middle"
x=1 2>/dev/null && echo operator
let x=1 # comment

# Bash doesn't look into these before executing them
declare -A map
map[:key]=1
map[two words]=2
map+=([/usr/include/x.h]=lib-dev [1.2.3]=version)
if [ -z "$x" ] || false; then echo ${x:-${(k)map}}; fi || echo
((echo nested; true) || true)
false || ! false && echo $((echo substitution); (echo here))
eval arr=( $(
  echo in eval) )
for ((i = 0; i < 1; i++)); do
  cat <<EOF
$(for ((j = 0; j < 1; j++)); do echo in heredoc; done)
EOF
done
