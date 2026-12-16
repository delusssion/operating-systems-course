# Lab 4 — memory-mapped files and signals (variant 2)

Same task as in [lab2](../lab2), but without pipes. Parent reads a file name,
creates a temporary file, maps it into memory (`mmap` with `MAP_SHARED`) and
starts `child` (`fork` + `execl`). The child maps the same file, so both
processes see one `SharedData` struct (`shared.h`).

1. The parent puts a line like `1.5 2 3` into the mapped file and sends `SIGUSR1`.
2. The child sums the float numbers, writes the sum to the result file,
   puts the answer into the mapped file and sends `SIGUSR2`.
3. On Ctrl+D the parent sets `finish`, sends `SIGUSR1` and waits for the child.

Lines longer than 4096 bytes are sent in several parts. The signals are blocked
and are received only inside `sigsuspend`, so they can not be lost.
If the child dies, the parent gets `SIGCHLD`. If the parent dies, the child
notices it with `getppid` (checked once a second by `alarm`).

```
make
./parent              # interactive, finish with Ctrl+D
./parent < input.txt  # example input
cat result.txt
```

Run from this directory: the parent starts `./child`.
