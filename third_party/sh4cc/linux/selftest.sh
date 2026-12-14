#!/bin/sh
# No prebuilt hello ELF is part of the image. Both stages run on the guest.
set -e
rm -f /tmp/sh4cc-hello
cc /examples/hello.c -o /tmp/sh4cc-hello
status=0
output=$(/tmp/sh4cc-hello) || status=$?
echo "$output"
if [ "$output" = "Hello from sh4cc 42" ] && [ "$status" -eq 42 ]; then
    echo "SH4CC NATIVE COMPILE LINK RUN OK"
    for name in arrays fileio args; do
        cc "/examples/$name.c" -o "/tmp/c-$name"
    done
    result=$(/tmp/c-arrays)
    echo "$result"
    [ "$result" = "C arrays 12345 fib=55" ]
    result=$(/tmp/c-fileio)
    echo "$result"
    [ "$result" = "C file linux bytes=5" ]
    result=$(/tmp/c-args exword 42)
    echo "$result"
    [ "$result" = "C args exword 42 hex=2a" ]
    echo "SH4CC C EXAMPLES PASS"
else
    echo "SH4CC NATIVE CHECK FAILED status=$status"
    exit 1
fi
