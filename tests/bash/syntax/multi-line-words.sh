#!/usr/bin/env bash
# Every command in this file is executed, see substitutions.sh

# The line of [[ ]] depends on the kind of the condition
[[ a == a
]]
[[

-n a

]]
[[ ! -z a
]]
[[ ( a == a
)

]]
[[ a == a &&
b == b
]]
[[ -z a || ( b == b )

]]

# Newlines in parts of commands in printed substitutions
z='a
b'
a=$(
((1 +

1))
: after-arithmetic
for ((i = 0;
i < $(: in-loop

echo 1);
i++)); do
  : for
done
: after-for
)
b=$(
echo "${z%
*}"
: after-expansion
echo $((1 +
$(: in-arithmetic;

echo 2)
))
: after-arithmetic-expansion
)
c=$(
case "$z" in
x|"a
b")
  : in-case
;;
esac
: after-case
)

# Backslash-newlines are removed if the delimiter isn't quoted
d=$(
cat <<EOF
a \
b
EOF
: after-unquoted
cat <<'EOF'
a \
b
EOF
: after-quoted
)
e=`cat <<EOF
a \
b
EOF
: after-backquoted`
: end

# In printed substitutions, bash counts more lines than there are in the source.
# These have to exist for the report.
#
#
#
#
