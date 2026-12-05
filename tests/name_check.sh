#!/bin/bash
# Kohaku follows the style of vintage hardware but uses no real product, company or model name anywhere: not in a
# file, not in a commit message. This fails the build if one slips in. The names are put together from pieces here
# so that this file does not contain them itself.
#   1) every tracked text file except LICENSE: the strict pattern (no word boundaries, any case)
#   2) LICENSE (the AGPL text, which has the words where they belong to other words): whole words only
#   3) every commit message: the strict pattern
a='Ne'; b='ve'; c='A'; d='MS'; e='Ru'; f='pert'; g='336'; h='09'; i='22'; j='54'; k='10'; l='73'
m='Mari'; n='nair'; o='S'; p='t'; q='Iv'; r='es'; s='Pul'; t='tec'; u='Fair'; v='child'; w='Tele'; x='tronix'
strict="${a}${b}|${c}${d}|${e}${f}|${g}${h}|${i}${j}|${k}${l}|${m}${n}|${o}${p}\.? ?${q}${r}|${s}${t}|${u}${v}|${w}${x}"
words="\b(${a}${b}|${c}${d}|${e}${f}|${m}${n}|${s}${t}|${u}${v}|${w}${x})\b|\b${o}${p}\.? ?${q}${r}\b|\b(${g}${h}|${i}${j}|${k}${l})\b"
fail=0
if git grep -nIiE "$strict" -- . ':!LICENSE'; then echo "name check failed (files)"; fail=1; fi
if git grep -nIiE "$words" -- LICENSE; then echo "name check failed (LICENSE)"; fail=1; fi
if git log --format=%B | grep -niE "$strict"; then echo "name check failed (commit messages)"; fail=1; fi
[ $fail -eq 0 ] && echo "name check passed"
exit $fail
