// Консольный клиент. Главный поток читает команды, второй печатает входящие сообщения.

#include <sys/select.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <ctime>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include "connection.hpp"

namespace {

constexpr char kHelp[] =
    "Команды:\n"
    "  /msg <логин> <текст>     личное сообщение\n"
    "  /create <группа>         создать группу\n"
    "  /join <группа>           вступить в группу\n"
    "  /add <группа> <логин>    добавить пользователя в свою группу\n"
    "  /g <группа> <текст>      сообщение в группу\n"
    "  /leave <группа>          выйти из группы\n"
    "  /members <группа>        участники группы\n"
    "  /groups                  список групп\n"
    "  /users                   кто в сети\n"
    "  /help                    эта справка\n"
    "  /quit                    выход";

std::mutex outputMutex;
const bool interactive = isatty(STDIN_FILENO) != 0 && isatty(STDOUT_FILENO) != 0;

void print(const std::string& line) {
    const std::lock_guard<std::mutex> lock(outputMutex);
    if (interactive) {
        std::cout << "\r\033[K" << line << "\n> " << std::flush;
    } else {
        std::cout << line << std::endl;
    }
}

std::string formatTime(int64_t value) {
    const auto time = static_cast<time_t>(value);
    tm local{};
    localtime_r(&time, &local);
    char buffer[16];
    return std::string(buffer, strftime(buffer, sizeof(buffer), "%H:%M:%S", &local));
}

std::string describe(const Message& message, const std::string& login) {
    const std::string from = getField(message.from);
    const std::string target = getField(message.target);
    const std::string text = getField(message.text);
    switch (message.type) {
        case Type::DirectMessage:
            return formatTime(message.time) + " " +
                   (from == login ? "вы -> " + target : from) + ": " + text;
        case Type::GroupMessage:
            return formatTime(message.time) + " [" + target + "] " +
                   (from == login ? "вы" : from) + ": " + text;
        case Type::Error:
            return "Ошибка: " + text;
        default:
            return text;
    }
}

// Читает строки, но раз в секунду возвращает управление, чтобы проверить сервер.
class Input {
public:
    enum class Status { Line, Timeout, End };

    Status next(std::string& line) {
        while (true) {
            const size_t end = buffer_.find('\n');
            if (end != std::string::npos) {
                line = buffer_.substr(0, end);
                buffer_.erase(0, end + 1);
                return Status::Line;
            }
            if (finished_) {
                line = std::exchange(buffer_, "");
                return line.empty() ? Status::End : Status::Line;
            }
            fd_set set;
            FD_ZERO(&set);
            FD_SET(STDIN_FILENO, &set);
            timeval timeout{1, 0};
            const int ready = select(STDIN_FILENO + 1, &set, nullptr, nullptr, &timeout);
            if (ready == 0 || (ready < 0 && errno == EINTR)) {
                return Status::Timeout;
            }
            char chunk[4096];
            const ssize_t count = ready < 0 ? -1 : read(STDIN_FILENO, chunk, sizeof(chunk));
            if (count > 0) {
                buffer_.append(chunk, static_cast<size_t>(count));
            } else if (count == 0 || errno != EINTR) {
                finished_ = true;
            }
        }
    }

private:
    std::string buffer_;
    bool finished_ = false;
};

// Разбирает команду. Если отправлять нечего, сам печатает причину.
std::optional<Message> parse(const std::string& line) {
    std::istringstream stream(line);
    std::string command;
    std::string target;
    std::string text;
    stream >> command >> target >> std::ws;
    std::getline(stream, text);

    if (command.empty()) {
        return std::nullopt;
    }
    if (command == "/help") {
        print(kHelp);
        return std::nullopt;
    }
    if (command == "/users") {
        return makeMessage(Type::ListUsers);
    }
    if (command == "/groups") {
        return makeMessage(Type::ListGroups);
    }

    Type type{};
    bool needsText = false;
    if (command == "/msg") {
        type = Type::Direct;
        needsText = true;
    } else if (command == "/g") {
        type = Type::GroupSend;
        needsText = true;
    } else if (command == "/add") {
        type = Type::GroupAdd;
        needsText = true;
    } else if (command == "/create") {
        type = Type::GroupCreate;
    } else if (command == "/join") {
        type = Type::GroupJoin;
    } else if (command == "/leave") {
        type = Type::GroupLeave;
    } else if (command == "/members") {
        type = Type::ListMembers;
    } else {
        print("Неизвестная команда. Список команд: /help");
        return std::nullopt;
    }
    if (target.empty() || needsText == text.empty()) {
        print("Неверные аргументы. Список команд: /help");
        return std::nullopt;
    }
    if (target.size() >= kNameSize) {
        print("Имя длиннее " + std::to_string(kNameSize - 1) + " байт");
        return std::nullopt;
    }
    if (text.size() >= kTextSize) {
        print("Сообщение длиннее " + std::to_string(kTextSize - 1) + " байт");
        return std::nullopt;
    }
    return makeMessage(type, target, text);
}

// Спрашивает логин, пока сервер его не примет. nullptr — ввод закончился.
std::unique_ptr<Connection> connect(const std::string& path, std::string& login, Input& input) {
    while (true) {
        while (login.empty()) {
            std::cout << "Логин: " << std::flush;
            Input::Status status;
            while ((status = input.next(login)) == Input::Status::Timeout) {
            }
            if (status == Input::Status::End) {
                return nullptr;
            }
        }
        try {
            return std::make_unique<Connection>(path, login);
        } catch (const LoginError& e) {
            std::cout << "Ошибка: " << e.what() << std::endl;
            login.clear();
        }
    }
}

int run(const std::string& path, std::string login) {
    Input input;
    const std::unique_ptr<Connection> connection = connect(path, login, input);
    if (!connection) {
        return 0;
    }
    print("Вы вошли как " + login + ". Список команд: /help");

    std::atomic<bool> finished{false};
    bool polite = false;  // сервер подтвердил выход
    std::thread receiver([&] {
        while (const auto message = connection->receive()) {
            if (message->type == Type::Bye) {
                polite = true;
                break;
            }
            print(describe(*message, login));
        }
        if (!polite) {
            print("Связь с сервером потеряна");
        }
        finished = true;
    });

    std::string line;
    while (!finished) {
        const Input::Status status = input.next(line);
        if (status == Input::Status::Timeout) {
            connection->checkServer();
            continue;
        }
        if (status == Input::Status::End || line == "/quit") {
            connection->send(makeMessage(Type::Quit));
            break;
        }
        if (const auto message = parse(line)) {
            connection->send(*message);
        } else if (interactive && line.empty()) {
            print("");
        }
    }
    // Пока ждём подтверждения выхода, сервер может упасть.
    while (!finished && connection->checkServer()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    receiver.join();
    if (interactive) {
        std::cout << "\r\033[K" << std::flush;
    }
    return polite ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    std::string path = kDefaultPath;
    int option = 0;
    while ((option = getopt(argc, argv, "f:")) != -1) {
        if (option != 'f') {
            std::cerr << "Использование: " << argv[0] << " [-f файл] [логин]\n";
            return 2;
        }
        path = optarg;
    }
    try {
        return run(path, optind < argc ? argv[optind] : "");
    } catch (const std::exception& e) {
        std::cerr << "Ошибка: " << e.what() << "\nПроверьте, что сервер запущен.\n";
        return 1;
    }
}
