#!/bin/sh
# Compile Java source on Linux itself. The initramfs has no Hello.class.
set -e
rm -f /tmp/Hello.class
sh4jc -d /tmp /examples/Hello.java
[ -s /tmp/Hello.class ]
result=$(sh4jvm -Xmx524288 -cp /tmp Hello)
echo "$result"
[ "$result" = "Hello from SH4JC 42" ]
echo "SH4JC JVM NATIVE PASS"
