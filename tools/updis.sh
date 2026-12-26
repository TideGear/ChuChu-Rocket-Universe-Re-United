#!/bin/bash
# updis.sh <rva> <len>: disassemble UnityPlayer.dll with call targets symbolized
cd "$(dirname "$0")/.."; B=work/llvm/$(ls work/llvm)/bin; U=work/unitywin/player/Variations/win64_nondevelopment_il2cpp/UnityPlayer.dll
s=$(printf '0x%x' $((0x180000000 + $1))); e=$(printf '0x%x' $((0x180000000 + $1 + $2)))
$B/llvm-objdump -d --no-show-raw-insn --x86-asm-syntax=intel --start-address=$s --stop-address=$e $U | grep -E '^ *18' > /tmp/ud.txt
grep -oE '(call|jmp)\s+0x[0-9a-f]+' /tmp/ud.txt | grep -oE '0x[0-9a-f]+' | sort -u > /tmp/t.txt
while read t; do n=$($B/llvm-symbolizer --obj=$U --functions=linkage --demangle $t | head -1 | cut -c1-110 | sed 's/[&/\\]/\\&/g'); echo "s/\\(call\\|jmp\\)\\(.*\\)$t.*/\\1\\2$t ; $n/"; done < /tmp/t.txt > /tmp/s.sed
sed -f /tmp/s.sed /tmp/ud.txt
