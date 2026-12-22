#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Builds and runs the tests on an AArch64 Mac, then checks the built module.
set -e
cd "$(dirname "$0")/.."
D=${DEVKITPRO:-/opt/devkitpro}
P=$D/devkitA64/bin/aarch64-none-elf-
O=build/tests
mkdir -p $O
sed 's/ALIGN(0x1000)/ALIGN(0x4000)/' module.ld > $O/fake.ld # macOS has 16 KiB pages.
F="-mcpu=cortex-a76 -fPIC -ffixed-x18 -O2 -fno-exceptions -fno-rtti -nostdlib -nostartfiles -fno-asynchronous-unwind-tables"
L="-shared -Wl,-Bsymbolic -Wl,-T,$O/fake.ld -Wl,--build-id=sha1 -Wl,-z,max-page-size=0x4000"
for hash in sysv gnu; do
    ${P}g++ $F $L -Wl,--hash-style=$hash source/crt0.s tests/fake_sdk.cpp -o $O/sdk-$hash.so
    ${P}g++ $F $L -Wl,--hash-style=$hash source/crt0.s tests/fake_game.cpp -o $O/game-$hash.so
done
clang -std=gnu11 -g -O1 -Wall -Wextra -Wno-unused-but-set-variable -DNP_HOST_TEST -DHELD_MS=200 -Itests -Isource tests/host_test.c \
    source/stubs.S source/hook.c source/amiibo.c source/modules.c source/log.c source/util.c -o $O/host_test
for hash in sysv gnu; do for slots in writable readonly executeonly; do
    $O/host_test $O/game-$hash.so $O/sdk-$hash.so $slots ${TAG:+"$TAG"}
    POLL=1 $O/host_test $O/game-$hash.so $O/sdk-$hash.so $slots
    WAIT=1 $O/host_test $O/game-$hash.so $O/sdk-$hash.so $slots
    NOTHREADS=1 $O/host_test $O/game-$hash.so $O/sdk-$hash.so $slots
    LATE=1 $O/host_test $O/game-$hash.so $O/sdk-$hash.so $slots
    HOLD=1 $O/host_test $O/game-$hash.so $O/sdk-$hash.so $slots
done; done

# The kernel ends a game that makes a call its permissions lack. These are the
# calls that exlaunch's application.json lists for a normal game.
make -s build/subsdk9
for n in $(${P}objdump -d build/kaiibo.elf | awk '$3 == "svc" { sub("#", "", $4); print $4 }' | sort -u); do
    d=$((n))
    if { [ $d -ge 1 ] && [ $d -le 41 ]; } || { [ $d -ge 44 ] && [ $d -le 45 ]; } || [ $d -eq 47 ] ||
        { [ $d -ge 50 ] && [ $d -le 54 ]; } || [ $d -eq 95 ]; then :; else
        echo "FAILED: the module calls svc $n, which games may not"; exit 1
    fi
    ok="$ok $n"
done
[ -n "$ok" ] && echo "passed (kernel calls:$ok)"
# MOD0 has the SDK's fields after the module object (the game SDK reads them;
# text there crashed Big Walk): RELRO empty, the name "kaiibo", the build ID
# note, then zeros, 64 bytes in all.
m=$(${P}nm build/kaiibo.elf | awk '$3 == "__nx_mod0" { print $1 }')
words() { ${P}objdump -s --start-address=$(($1)) --stop-address=$(($1 + $2)) build/kaiibo.elf |
    awk '/^ [0-9a-f]+ / { for (i = 2; i <= 5; i++) if ($i ~ /^[0-9a-f]+$/ && length($i) <= 8) printf "%s", $i } END { print "" }'; }
le() { echo "$1" | cut -c$(($2 * 8 + 1))-$(($2 * 8 + 8)) | sed 's/\(..\)\(..\)\(..\)\(..\)/\4\3\2\1/'; }
h=$(words 0x$m 0x5c)
ok=1
s32() { v=$((0x$1)); [ $v -ge 2147483648 ] && v=$((v - 4294967296)); echo $v; }
name=$((0x$m + $(s32 $(le "$h" 9)))); name_end=$((0x$m + $(s32 $(le "$h" 10))))
note=$((0x$m + $(s32 $(le "$h" 11)))); note_end=$((0x$m + $(s32 $(le "$h" 12))))
[ $name_end -le $((0x$m)) ] || ok=0 # (before MOD0, as Nintendo's)
n=$(words $name 4)
[ "$(le "$h" 7)$(le "$h" 8)" = "0000000000000000" ] || ok=0
[ "$(echo "$h" | cut -c105-184)" = "$(printf '0%.0s' $(seq 80))" ] || ok=0
[ $((name_end - name)) = 14 ] && [ "$(words $((name + 8)) 6)" = "6b616969626f" ] && [ "$n" = "00000000" ] || ok=0
[ $((note_end - note)) = 36 ] && [ "$(words $((note + 12)) 4)" = "474e5500" ] || ok=0
if [ $ok = 1 ]; then echo "passed (MOD0 fields)"; else echo "FAILED: MOD0 $h"; exit 1; fi
