# Лабораторная работа 1: профиль системных вызовов

Выбранная программа — `bash` (аналог Cmd и PowerShell в *nix), средство диагностики — `strace`.
Окружение: Ubuntu 24.04 (ядро 6.12, aarch64), bash 5.2.21, strace 6.8.

## Запуск

```
sudo apt install strace
./trace.sh
```

- `scenario.sh` — команды, которые выполняет bash;
- `trace.log` — полная трасса, `profile.txt` — сводка по числу вызовов и времени.

Ключи `strace`: `-f` следить и за дочерними процессами, `-c` посчитать вызовы, `-o` писать в файл.

## Сценарий

Bash записывает в файл две строки, выполняет `cat | grep`, запускает `sleep` в фоне,
завершает его через `kill`, ждёт и удаляет файл. Всего 477 системных вызовов.

## Группы системных вызовов

В скобках указано число вызовов из `profile.txt`.

| группа | вызовы | для чего |
|---|---|---|
| процессы | `clone` (4), `execve` (4), `wait4` (7), `getpid`, `getppid`, `getpgid` | запуск команд и ожидание их завершения |
| сигналы | `rt_sigaction` (43), `rt_sigprocmask` (56), `rt_sigreturn` (3), `kill` (1) | обработка `SIGCHLD`, защита от гонок при запуске, команда `kill` |
| каналы и дескрипторы | `pipe2` (1), `dup3` (7), `fcntl` (14), `close` (39) | конвейер `\|` и перенаправления `>`, `>>` |
| файлы | `openat` (18), `read` (20), `write` (4), `lseek` (9), `unlinkat` (1), `chdir` (1) | чтение сценария, запись в файл, `rm`, `cd` |
| информация о файлах | `newfstatat` (40), `fstat` (20), `faccessat` (12) | поиск программ в `PATH`, проверка прав |
| память | `mmap` (35), `munmap` (19), `mprotect` (20), `brk` (12) | загрузка библиотек и куча |
| пользователь и лимиты | `getuid`, `getgid`, `geteuid`, `getegid` (по 9), `prlimit64` (6) | проверка прав, размер стека |
| терминал | `ioctl` (7, все с ошибкой) | проверка, терминал ли это; ввод из файла, поэтому `ENOTTY` |
| сокеты | `socket` (2), `connect` (2, оба с ошибкой) | libc ищет службу `nscd`, чтобы узнать имя пользователя |
| запуск программы | `set_tid_address`, `set_robust_list`, `rseq`, `getrandom` | подготовка libc |

## Разбор ключевых мест

**Запись в файл** `echo "hello" > lab1_file.txt`. `echo` встроен в bash, новый процесс не нужен:

```
openat(AT_FDCWD, "lab1_file.txt", O_WRONLY|O_CREAT|O_TRUNC, 0666) = 3
dup3(3, 1, 0)  = 1
write(1, "hello\n", 6) = 6
dup3(10, 1, 0) = 1
```

Старый stdout заранее сохраняется в дескрипторе 10 и потом возвращается.
Для `>>` вместо `O_TRUNC` стоит `O_APPEND`.

**Конвейер** `cat lab1_file.txt | grep world`. Создаются канал и два процесса:

```
13  pipe2([3, 4], 0) = 0
13  clone(...)       = 14
13  clone(...)       = 15
14  dup3(4, 1, 0)                         stdout cat -> канал
15  dup3(3, 0, 0)                         stdin grep <- канал
14  execve("/usr/bin/cat", ["cat", "lab1_file.txt"], ...)
15  execve("/usr/bin/grep", ["grep", "world"], ...)
13  wait4(-1, ...)                        ожидание обоих
```

**Фоновый процесс и сигнал** `sleep 1 &`, `kill $!`:

```
13  clone(...) = 16
13  kill(16, SIGTERM) = 0
16  +++ killed by SIGTERM +++
13  --- SIGCHLD {si_code=CLD_KILLED, si_pid=16} ---
13  wait4(-1, [WTERMSIG(s) == SIGTERM], WNOHANG, NULL) = 16
```

Процессов создано 4, но `execve` тоже 4 вместе с самим bash (`bash`, `cat`, `grep`, `rm`).
Для `sleep` его нет: сигнал пришёл раньше, чем процесс успел запустить программу.

**Ошибки — это нормально.** Из 477 вызовов 35 вернули ошибку. Например, bash проверяет
`/usr/local/sbin/cat`, `/usr/local/bin/cat` и так далее, пока не найдёт программу (`ENOENT`),
а `wait4` возвращает `ECHILD`, когда детей больше нет.

## Сводка по лабораторным работам

Трассы сняты через `strace -f` в той же системе.

| лаба | ключевые вызовы | что делают |
|---|---|---|
| [2](../lab2) | `pipe2` (2), `clone`, `dup3` (2), `execve`, `read`/`write`, `wait4` | два канала, ребёнок с перенаправленными stdin и stdout |
| [3](../lab3) | `clone3`/`clone` с `CLONE_VM\|CLONE_THREAD`, `mmap` с `MAP_STACK`, `futex` | создание потоков, их стеки, ожидание в `pthread_join` |
| [4](../lab4) | `ftruncate`, `mmap` с `MAP_SHARED`, `kill`, `rt_sigsuspend`, `rt_sigaction`, `setitimer`, `unlinkat` | общий файл в памяти и обмен сигналами |
| [5](../lab5) | `openat` на `libimpl*.so`, `mmap`, `munmap` | загрузка и выгрузка библиотек |
| [6–8](../lab6-8) | `socket`, `bind`, `listen`, `accept4`, `connect`, `sendto`/`recvfrom`, `epoll_pwait`, `ppoll`, `eventfd2`, `clone`, `wait4`, `kill` | сообщения ZeroMQ по TCP, дерево процессов |

Как увидеть нужное место:

```
strace -f -e trace=pipe2,clone,dup3,execve,wait4 ./parent < input.txt                   # лаба 2
strace -f -e trace=clone,clone3,futex ./timsort -t 2 -n 1000                            # лаба 3
strace -f -e trace=mmap,ftruncate,kill,rt_sigsuspend,unlinkat ./parent < input.txt      # лаба 4
strace -e trace=openat,mmap,munmap ./program2 < input.txt                               # лаба 5
strace -f -e trace=socket,bind,connect,accept4,clone,execve,wait4 ./manager < input.txt # лабы 6-8
```

На x86-64 часть имён другая: например, `dup2` вместо `dup3` и `unlink` вместо `unlinkat`.

## Выводы

1. Функции C не всегда совпадают с системными вызовами: `fork` виден как `clone`, `waitpid` как `wait4`,
   `dup2` как `dup3`, `alarm` как `setitimer`. `dlopen` — это несколько `openat` и `mmap`.
2. Процесс и поток создаёт один и тот же вызов `clone`, разница во флагах: поток получает
   общую память (`CLONE_VM`) и общие дескрипторы (`CLONE_FILES`).
3. Общая память почти не видна в трассе: в лабе 4 обмен данными идёт без `read` и `write`,
   видны только сигналы. В лабе 2 каждая передача — это системный вызов.
4. Заметная часть вызовов относится не к самой задаче, а к запуску программы: загрузка libc,
   настройка памяти, поиск файлов.
