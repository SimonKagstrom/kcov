#!/usr/bin/env bash
# Every command in this file is executed. Bash 5.2 can't execute this, as it
# prints the substitutions again with a syntax error.

a=$(
if cat <<EOF
if
EOF
then
  echo then
fi
echo after-if
)
b=$(
while cat <<EOF
while
EOF
do
  echo do
  break
done
echo after-while
)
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
