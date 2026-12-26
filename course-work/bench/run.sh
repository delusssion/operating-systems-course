#!/bin/sh
# Запускает сервер, замеры и останавливает сервер. Аргумент — папка с программами.
set -e
bin=${1:-.}
file=$(mktemp -d)/bench.mmap
"$bin/server" "$file" > /dev/null &
server=$!
trap 'kill $server 2> /dev/null; wait $server; rm -rf "$(dirname "$file")"' EXIT
while [ ! -e "$file" ]; do sleep 0.1; done
sleep 0.2
"$bin/bench_messenger" "$file"
