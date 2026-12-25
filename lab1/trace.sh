#!/bin/bash

if ! command -v strace > /dev/null; then
    echo "error: strace is not installed" >&2
    exit 1
fi

strace -f -o trace.log bash scenario.sh
strace -f -c -o profile.txt bash scenario.sh
cat profile.txt
