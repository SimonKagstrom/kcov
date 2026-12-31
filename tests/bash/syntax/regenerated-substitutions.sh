#!/usr/bin/env bash
# Every command in this file is executed, see substitutions.sh. These are the
# less obvious cases of how bash prints substitutions again, and of the line
# where it expands substitutions in redirections.

# Process substitutions are printed again, too
mapfile -t a < <(
echo one

# comment
echo two
)
while read -r line; do
  : "$line"
done < <(
  for n in 1; do echo "for$n"; done

  echo after-for
)

# Redirections of compound commands
f1() {
  b=$(
    while read -r line; do
      : "$line"
    done <<< "$(echo in-function)"
    echo d
  )
}
f1
c=$(
  # comment
  while read -r line; do
    : "$line"
  done <<< "$(echo in-substitution)"
  echo e
)
for n in 1; do
  : for-body
done <<< "$(
echo redirected-for)"
( : subshell

  : more
) <<< "$(
echo redirected-subshell
echo second)"

# Lists in function definitions
d=$(f2() {
  : background &
  echo f2
  wait
  echo f2-end
}
f2)
e=$(f3() {
  cat <<EOF
heredoc
EOF
  echo f3
  echo f3-end
}
f3)

# Substitutions in text which is used as it is are printed again
cat <<EOF > /dev/null
$(echo a $(

echo b
# comment
echo c
))
EOF
f=`echo $(
# comment
if true; then echo b; fi

echo c
)`
echo end

# In printed substitutions, bash counts more lines than there are in the source.
# These have to exist for the report.
#
#
#
#
#
#
#
#
#
#
