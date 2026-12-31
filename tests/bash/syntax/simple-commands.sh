#!/usr/bin/env bash
# Every command in this file is executed. The bash_syntax tests check that
# the lines kcov considers code are exactly the lines bash reports.

echo backslash \
  continuation
echo "multi-line
string" after
echo first "multi-line
string"
echo 'single
quoted' after
x=1 \
  y=2
x="multi-line
assignment" y="and
another" true
arr=(
  1
  2
)
declare -a decl=(
  1 2
)
local_v=$((
  1 + 2
))
export E1=1 \
  E2=2
unset E1 \
  E2
(( x = 1 +
   2 ))
[[ -n a &&
   -n b ]]
[[ -n "multi
line" ]]
[ -n a ] &&
  echo and
[ -n "" ] ||
  echo or
true \
  && echo "backslash before operator"
echo pipe |
  cat
! false
time true
read -r line <<< "here string"
echo "$line" >/dev/null 2>&1
>/dev/null echo "redirection first"
printf '%s\n' \
  "a" \
  "b" >/dev/null
echo one; echo two
true && {
  echo braced
}
( echo subshell )
{ echo group; }
cat <<EOF >/dev/null
heredoc
EOF
cat <<-EOF >/dev/null
	tab-stripped heredoc
	EOF
cat << "EOF" >/dev/null
quoted heredoc with $dollar
EOF
cat <<EOF | cat >/dev/null
piped heredoc
EOF
while read -r l; do
  echo "$l" >/dev/null
done <<EOF
heredoc
into loop
EOF
# A comment with "quotes" and << EOF
echo "# not a comment" # but this is
echo end
