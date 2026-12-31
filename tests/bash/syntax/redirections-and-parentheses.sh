#!/usr/bin/env bash
# Every command in this file is executed, see substitutions.sh

# Not reported by bash, but the substitutions in it are
log=/dev/null
> "$log"
>> "$log" <<< "$(
: in-redirection
: second)"
time
a=$(
: before

> "$log"
: after
)

# Commands starting with a redirection. In bash 5.3, the first one in a
# function or case item is on the line of the name or pattern.
>/dev/null echo first
usage() {

  >/dev/null echo usage
  >/dev/null echo second
}
usage
f1()
{
  if >/dev/null echo condition; then
    2>/dev/null : body
  fi
}
f1
function f2 {
  >/dev/null echo keyword
}
f2
case a in
a)
  >/dev/null echo after-newline
  >/dev/null echo second
;;
esac
case a in a)
  >/dev/null echo after-in
;;
esac
case a in (a)
  >/dev/null echo after-paren
;;
esac
b=$(f3() {
  >/dev/null echo in-substitution
}
f3
case a in
a)
  >/dev/null echo pattern
;; esac)

# Substitutions which look like arithmetic are used as they are
c=$((: c1

# comment
: c2) | cat)
echo $((: c3; : c4

: c5) ; : c6

: c7) > /dev/null
d="$((: d1

: d2) | cat)"

# Nested subshells which look like arithmetic
((: e1
: e2

: e3); : e4
: e5)
if ((: f1
: f2) && : f3)
then
  : f4
fi
( (: g1
: g2); : g3)
echo end

# In printed substitutions, bash counts more lines than there are in the source.
# These have to exist for the report.
#
#
#
#
