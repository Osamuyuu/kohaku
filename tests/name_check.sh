#!/bin/bash
# Kohaku follows the style of vintage hardware but uses no real product, company or model name anywhere: not in a
# file, not in a commit message. This fails the build if one slips in. The names are put together from pieces here
# so that this file does not contain them itself. Whole words, any case, in every tracked text file and every commit
# message (a name inside another word, like the letters of a short name inside an ordinary English word, is not one).
a='Ne'; b='ve'; c='A'; d='MS'; e='Ru'; f='pert'; g='336'; h='09'; i='22'; j='54'; k='10'; l='73'
m='Mari'; n='nair'; o='S'; p='t'; q='Iv'; r='es'; s='Pul'; t='tec'; u='Fair'; v='child'; w='Tele'; x='tronix'
words="\b(${a}${b}|${c}${d}|${e}${f}|${m}${n}|${s}${t}|${u}${v}|${w}${x})\b|\b${o}${p}\.? ?${q}${r}\b|\b(${g}${h}|${i}${j}|${k}${l})\b"
fail=0
if git grep -nIiE "$words"; then echo "name check failed (files)"; fail=1; fi
if git log --format=%B | grep -niE "$words"; then echo "name check failed (commit messages)"; fail=1; fi
[ $fail -eq 0 ] && echo "name check passed"
exit $fail
