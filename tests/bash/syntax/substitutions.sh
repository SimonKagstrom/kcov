#!/usr/bin/env bash
# Every command in this file is executed. The bash_syntax tests check that
# the lines kcov considers code are exactly the lines bash reports.
#
# Commands in command substitutions are reported relative to the line of the
# command containing the substitution. From bash 5.2, that is the line within
# the substitution as bash prints it again, which differs a lot from the
# source when it contains compound commands.

a=$(echo single)
b=$(
  echo leading newline
)
c=$(echo first
echo second)
d=$(
  echo with

  # blank and comment lines
  echo dropped
)
e=$(echo c1 \
  c2
echo c3)
f=$(true |
  cat
echo after-pipe)
g=$(true &&
  echo and
echo after-and)
h=$(echo $(echo nested1
echo nested2))
echo "$(echo q1
echo q2)"
i="$(
echo in-quotes)"
j=`echo backtick1
echo backtick2`
k=(
  $(echo e1)
  $(echo e2)
)
x=; echo "${x:-$(echo default)}"

# Compound commands inside substitutions
l=$(for n in 1; do echo "for$n"; done)
m=$(if true; then echo if; fi)
n=$(while [ -z "$n" ]; do n=1; done; echo after-while)
o=$(case x in x) echo case ;; esac)
p=$( (echo subshell) )
q=$({ echo group; })
r=$(for n in 1; do
  echo for-body
done
echo after-for)
s=$(case x in
  x) echo case-body ;;
esac
echo after-case)
t=$(if true
then
  echo then-body
fi
echo after-if)
t2=$(for b in a b; do if [ $b = a ]; then echo then; else
  echo else-body
fi; done)
u=$(fn() { echo in-fn; }
fn
echo after-fn)
v=$(fn2() {
  echo in-fn2
}
fn2)
w=$(cat <<EOF
heredoc in substitution
EOF
echo after-heredoc)

cat <<EOF >/dev/null
$(echo in-heredoc)
EOF
while read -r line; do
  echo "$line"
done < <(echo procsub1
echo procsub2)
cat <(echo procsub3) >/dev/null
echo end
