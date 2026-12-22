#!/usr/bin/env bash
# Every command in this file is executed. The bash_syntax tests check that
# the lines kcov considers code are exactly the lines bash reports.
#
# Cases where bash's line numbers are surprising, or which parsers often
# don't parse the way bash does.

shopt -s extglob

# Redirections of compound commands at the top level are expanded at the
# line where bash stopped reading: the end of the complete command
if true; then
  while read -r l; do :; done <<< "$(echo nested-in-if)"
fi
{
  while read -r l; do :; done < <(echo nested-in-group)
  echo after
}
while read -r l; do
  :
done <<EOF
$(echo heredoc-on-loop)
EOF
while true; do
  while read -r l; do :; done <<< "$(echo nested-in-while)"
  break
done
(( x = 1,
   y = 2 ))
z=$(( w = 3,
      v = 4 ))
declare -A map=(
  [a]=1
  [b]=2
)
arr=([0]=a
  [1]=b)
fn() {
  local out=$(echo local-comsub
    echo second)
  local a=1 \
    b=2
  [[ $out =~ ^local ]] && echo regex
  case "$out" in
    @(x|local*)) echo extglob ;;
  esac
  cat <<EOF
$(echo heredoc-in-fn)
EOF
  { echo grp; } > "$(echo /dev/null)"
}
fn
redir() {
  echo redirected-fn
} > /dev/null
redir
let "q = 1 + 2"
((q++))
for ((i = 0; i < 1; i++)); do
  while read -r l; do :; done <<< "$(echo in-arith-for)"
done
echo "a $(echo in-string
echo second-in-string) b"
true && while read -r l; do :; done <<< "$(echo in-list)"
echo end
r1=$(echo one) 2>/dev/null
echo after-redirected-assignment
r2=1 2>/dev/null && echo and-after
r3=1 >/dev/null; echo semi-after
r4=1 r5=2 2>/dev/null
echo last

# Multi-line words in different positions (bash 5.3 changed these), and case
# commands in substitutions
a=$(case y in
  x) echo one ;;
  y) echo two ;;
  *) echo three ;;
esac
echo after)
b=$(case y in x) echo one ;; y) echo two ;; esac; echo after2)
[ -n "multi
line" ] && echo t1
[[ -n "multi
line" ]] && echo t2
case "multi
line" in *) echo c ;; esac
for w in "multi
line"; do echo f; done
declare x="multi
line"
cmd="echo"; $cmd "multi
line"
>/dev/null echo "multi
line"
