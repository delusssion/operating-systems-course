"""Сквозные тесты: настоящие процессы сервера и клиентов.

Запуск: python3 tests/e2e.py <папка с программами>
"""

import os
import signal
import subprocess
import sys
import tempfile
import threading
import time
from concurrent.futures import ThreadPoolExecutor

BIN = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else ".")
MAX_CLIENTS = 64


class Process:
    def __init__(self, *args):
        self.process = subprocess.Popen(
            args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.output = ""
        self.changed = threading.Condition()
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.process.stdout:
            with self.changed:
                self.output += line.decode()
                self.changed.notify_all()

    def send(self, line):
        self.process.stdin.write((line + "\n").encode())
        self.process.stdin.flush()

    def expect(self, text, timeout=10):
        with self.changed:
            found = self.changed.wait_for(lambda: text in self.output, timeout)
            assert found, f"нет строки {text!r}, вывод:\n{self.output[-2000:]}"

    def wait(self, code, timeout=10):
        actual = self.process.wait(timeout)
        assert actual == code, f"код {actual} вместо {code}, вывод:\n{self.output[-2000:]}"

    def kill(self, sig):
        self.process.send_signal(sig)


class Environment:
    def __init__(self, path):
        self.path = path
        self.processes = []

    def server(self):
        return self._start("server", self.path)

    def client(self, login):
        client = self._start("client", "-f", self.path, login)
        client.expect(f"Вы вошли как {login}")
        return client

    def raw_client(self, *args):
        return self._start("client", "-f", self.path, *args)

    def _start(self, name, *args):
        process = Process(os.path.join(BIN, name), *args)
        self.processes.append(process)
        if name == "server":
            process.expect("\n")
        return process

    def close(self):
        # Сервер завершается по SIGTERM, чтобы не оставлять семафоры в системе.
        for process in self.processes:
            if process.process.poll() is None:
                process.kill(signal.SIGCONT)
                process.kill(signal.SIGTERM)
        for process in self.processes:
            process.process.wait(10)


def test_chat(env):
    server = env.server()
    anna, boris, vera = env.client("anna"), env.client("boris"), env.client("вера")
    anna.send("/msg boris привет, Борис")
    boris.expect("anna: привет, Борис")
    anna.expect("вы -> boris: привет, Борис")
    anna.send("/create os")
    anna.expect("Группа os создана")
    boris.send("/join os")
    anna.expect("boris теперь в группе")
    anna.send("/add os вера")
    vera.expect("вера теперь в группе")
    boris.send("/g os всем привет")
    for client in (anna, vera):
        client.expect("[os] boris: всем привет")
    vera.send("/leave os")
    vera.expect("Вы вышли из группы os")
    boris.send("/g os секрет")
    anna.expect("секрет")
    vera.send("/quit")
    vera.wait(0)
    assert "секрет" not in vera.output
    server.kill(signal.SIGTERM)
    server.wait(0)
    anna.wait(1)
    anna.expect("Связь с сервером потеряна")
    assert not os.path.exists(env.path)


def test_login_taken(env):
    env.server()
    env.client("anna")
    second = env.raw_client("anna")
    second.expect("уже занят")
    second.send("anna2")
    second.expect("Вы вошли как anna2")


def test_killed_client(env):
    env.server()
    anna, boris = env.client("anna"), env.client("boris")
    anna.send("/create os")
    anna.send("/add os boris")
    boris.expect("boris теперь в группе")
    boris.kill(signal.SIGKILL)
    boris.process.wait(10)
    anna.expect("boris отключился")
    env.client("boris")


def test_killed_server(env):
    server = env.server()
    anna = env.client("anna")
    server.kill(signal.SIGKILL)
    server.process.wait(10)
    anna.wait(1)
    anna.expect("Связь с сервером потеряна")
    late = env.raw_client("late")
    late.wait(1)
    env.server()
    env.client("anna")


def test_second_server(env):
    env.server()
    second = env.server()
    second.expect("уже запущен")
    second.wait(1)
    env.client("anna")


def test_order_under_load(env):
    # Сообщений намного больше, чем ячеек в буфере: ничего не теряется и порядок сохраняется.
    env.server()
    anna, boris = env.client("anna"), env.client("boris")
    count = 5000
    for i in range(count):
        anna.send(f"/msg boris n{i}")
    boris.expect(f"n{count - 1}\n", 30)
    numbers = [int(l.rsplit("n", 1)[1]) for l in boris.output.splitlines() if "anna: n" in l]
    assert numbers == list(range(count)), f"получено {len(numbers)}"


def test_stuck_client(env):
    # Остановленный клиент не мешает остальным, а при переполнении очереди отключается.
    server = env.server()
    anna, boris, vera = env.client("anna"), env.client("boris"), env.client("vera")
    boris.kill(signal.SIGSTOP)
    for i in range(1500):
        anna.send(f"/msg boris n{i}")
    server.expect("не читает сообщения", 20)
    anna.send("/msg vera работает")
    vera.expect("anna: работает")
    boris.kill(signal.SIGCONT)
    boris.wait(1)
    env.client("boris")


def test_all_slots(env):
    env.server()
    clients = [env.client(f"user{i}") for i in range(MAX_CLIENTS)]
    extra = env.raw_client("extra")
    extra.wait(1)
    extra.expect("нет свободных мест")
    clients[0].send("/quit")
    clients[0].wait(0)
    time.sleep(0.2)
    env.client("extra")


def run(test):
    with tempfile.TemporaryDirectory() as directory:
        env = Environment(os.path.join(directory, "messenger.mmap"))
        try:
            test(env)
        finally:
            env.close()


def main():
    # У каждого теста свой сервер и свой файл, поэтому тесты можно выполнять параллельно.
    tests = [value for name, value in globals().items() if name.startswith("test_")]
    with ThreadPoolExecutor(max_workers=4) as pool:
        futures = [(test, pool.submit(run, test)) for test in tests]
    for test, future in futures:
        future.result()
        print(f"{test.__name__}: OK")


main()
