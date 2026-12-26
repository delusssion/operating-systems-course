#pragma once

// Формат сообщений и раскладка отображаемого файла. Общий для сервера и клиента.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>

constexpr char kDefaultPath[] = "/tmp/osi-messenger.mmap";
constexpr uint32_t kMagic = 0x4D534752;  // "MSGR"
constexpr uint32_t kVersion = 1;
constexpr int kMaxClients = 64;
constexpr uint32_t kRingSize = 64;  // степень двойки
constexpr size_t kNameSize = 32;    // вместе с завершающим нулём
constexpr size_t kTextSize = 1024;  // вместе с завершающим нулём

enum class Type : uint32_t {
    // клиент -> сервер
    Login,
    Direct,
    GroupCreate,
    GroupJoin,
    GroupAdd,
    GroupLeave,
    GroupSend,
    ListUsers,
    ListGroups,
    ListMembers,
    Quit,
    // сервер -> клиент
    LoginOk,
    Error,
    Info,
    DirectMessage,
    GroupMessage,
    Bye,
};

struct Message {
    Type type;
    int64_t time;            // ставит сервер
    char from[kNameSize];    // ставит сервер
    char target[kNameSize];  // логин получателя или имя группы
    char text[kTextSize];
};
static_assert(std::is_trivially_copyable_v<Message>);

// Копирует строку в поле фиксированного размера, лишнее отбрасывает.
template <size_t N>
void setField(char (&field)[N], const std::string& value) {
    const size_t length = std::min(value.size(), N - 1);
    std::memcpy(field, value.data(), length);
    std::memset(field + length, 0, N - length);
}

// Не полагается на завершающий ноль: содержимое общей памяти пишет другой процесс.
template <size_t N>
std::string getField(const char (&field)[N]) {
    return std::string(field, strnlen(field, N));
}

inline Message makeMessage(Type type, const std::string& target = "",
                           const std::string& text = "") {
    Message message{};
    message.type = type;
    setField(message.target, target);
    setField(message.text, text);
    return message;
}

// Кольцевой буфер: ровно один писатель и один читатель, поэтому мьютекс не нужен.
// Индексы только растут, номер ячейки — остаток от деления на kRingSize.
class Ring {
public:
    bool push(const Message& message) {
        const uint32_t tail = tail_.load(std::memory_order_relaxed);
        if (tail - head_.load(std::memory_order_acquire) >= kRingSize) {
            return false;
        }
        items_[tail % kRingSize] = message;
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    bool pop(Message& message) {
        const uint32_t head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire)) {
            return false;
        }
        message = items_[head % kRingSize];
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    // Можно вызывать, только когда второй процесс буфером уже не пользуется.
    void reset() {
        head_.store(0, std::memory_order_relaxed);
        tail_.store(0, std::memory_order_relaxed);
    }

private:
    // Разные кеш-линии, чтобы читатель и писатель не мешали друг другу.
    alignas(64) std::atomic<uint32_t> head_{0};
    alignas(64) std::atomic<uint32_t> tail_{0};
    alignas(64) Message items_[kRingSize];
};

// Место одного клиента.
struct Slot {
    std::atomic<int32_t> owner{0};     // pid клиента, 0 — место свободно
    std::atomic<uint32_t> closed{0};   // клиент закончил работу с местом
    std::atomic<uint32_t> kicked{0};   // сервер отключил клиента
    std::atomic<uint32_t> waiting{0};  // сервер ждёт свободных ячеек в toClient
    Ring toServer;
    Ring toClient;
};

struct SharedRegion {
    uint32_t magic = kMagic;
    uint32_t version = kVersion;
    int32_t serverPid = 0;
    std::atomic<uint32_t> stopping{0};
    Slot slots[kMaxClients];
};

// Только lock-free атомики корректно работают между процессами.
static_assert(std::atomic<uint32_t>::is_always_lock_free);
static_assert(std::atomic<int32_t>::is_always_lock_free);
