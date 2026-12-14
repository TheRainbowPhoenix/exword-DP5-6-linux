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
else
    echo "SH4CC NATIVE CHECK FAILED status=$status"
    exit 1
fi
