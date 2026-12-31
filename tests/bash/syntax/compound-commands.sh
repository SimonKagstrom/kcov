#!/usr/bin/env bash
# Every command in this file is executed. The bash_syntax tests check that
# the lines kcov considers code are exactly the lines bash reports.

for value in a b c; do
  if [ "$value" = a ]; then
    echo is-a
  elif [ "$value" = b ]
  then
    echo is-b
  else
    echo is-c
  fi

  case "$value" in
    a)
      echo case-a
      ;;
    (b) echo case-b ;;
    c|d) echo case-c
      ;;
  esac
done

i=0
while [ $i -lt 2 ]; do
  i=$((i + 1))
done
until [ $i -eq 0 ]; do
  i=$((i - 1))
done
for word in one \
  two; do
  echo "$word"
done
for ((j = 0; j < 2; j++)); do
  echo "$j"
done
for ((j = 0;
  j < 1;
  j++)); do
  echo multi-line
done
select s in first second; do
  echo "$s"
  break
done <<< "1" 2>/dev/null

function keyword_fn() {
  echo keyword_fn
}
paren_fn() # comment
{
  echo paren_fn
}
function keyword_only {
  echo keyword_only
}
one_line_fn() { echo one_line_fn; }
subshell_fn() (
  echo subshell_fn
)
keyword_fn
paren_fn
keyword_only
one_line_fn
subshell_fn

if true; then echo inline-if; fi
[[ $i -eq 0 ]] && echo done

# Redirections of compound commands in functions are expanded at the line
# where the function body starts
redirect_fn()
{
  local line
  while read -r line; do
    echo "$line"
  done <<< "$(echo herestring)"
  for line in 1; do
    echo "$line"
  done > "$(echo /dev/null)"
}
redirect_fn
redirect_loop_fn() {
  local i line
  for i in 1; do
    while read -r line; do
      echo "$i $line"
    done <<< "$(echo in-for)"
  done
  case x in
    x)
      while read -r line; do :; done <<< "$(echo in-case)"
      ;;
  esac
}
redirect_loop_fn
for i in 1; do
  while read -r line; do :; done <<< "$(echo top-level-for)"
done
