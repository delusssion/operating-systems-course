// Модульные тесты логики: сообщения складываются в вектор, связь не нужна.

#include <utility>
#include <vector>

#include "../src/messenger.hpp"
#include "check.hpp"

namespace {

struct Fixture {
    std::vector<std::pair<int, Message>> sent;
    Messenger messenger{[this](int client, const Message& m) { sent.emplace_back(client, m); }};

    // Выполняет запрос и оставляет в sent только ответы на него.
    void request(int client, Type type, const std::string& target = "",
                 const std::string& text = "") {
        sent.clear();
        messenger.handle(client, makeMessage(type, target, text));
    }
    bool onlyError() const { return sent.size() == 1 && sent[0].second.type == Type::Error; }
    int count(int client, Type type) const {
        int result = 0;
        for (const auto& [to, message] : sent) {
            result += to == client && message.type == type;
        }
        return result;
    }
};

void testLogin() {
    Fixture f;
    f.request(0, Type::ListUsers);
    CHECK(f.onlyError());
    f.request(0, Type::Login, "");
    CHECK(f.onlyError());
    f.request(0, Type::Login, "два слова");
    CHECK(f.onlyError());
    f.request(0, Type::Login, "аня");
    CHECK(f.count(0, Type::LoginOk) == 1);
    f.request(0, Type::Login, "другой");
    CHECK(f.onlyError());
    f.request(1, Type::Login, "аня");
    CHECK(f.onlyError());
    f.messenger.disconnect(0);
    f.messenger.disconnect(0);
    f.request(1, Type::Login, "аня");
    CHECK(f.count(1, Type::LoginOk) == 1);
}

void testDirect() {
    Fixture f;
    f.request(0, Type::Login, "anna");
    f.request(1, Type::Login, "boris");
    f.request(0, Type::Direct, "boris", "привет\x1b[2J");
    CHECK(f.sent.size() == 2);
    CHECK(f.count(0, Type::DirectMessage) == 1 && f.count(1, Type::DirectMessage) == 1);
    CHECK(getField(f.sent[0].second.from) == "anna");
    CHECK(getField(f.sent[0].second.text) == "привет [2J");
    f.request(0, Type::Direct, "anna", "себе");
    CHECK(f.sent.size() == 1);
    f.request(0, Type::Direct, "nobody", "?");
    CHECK(f.onlyError());
    f.request(0, Type::Direct, "boris", "");
    CHECK(f.onlyError());
}

void testGroups() {
    Fixture f;
    f.request(0, Type::Login, "anna");
    f.request(1, Type::Login, "boris");
    f.request(2, Type::Login, "vera");
    f.request(0, Type::GroupCreate, "os");
    CHECK(f.count(0, Type::Info) == 1);
    f.request(1, Type::GroupCreate, "os");
    CHECK(f.onlyError());
    f.request(1, Type::GroupSend, "os", "я не участник");
    CHECK(f.onlyError());
    f.request(1, Type::GroupAdd, "os", "vera");
    CHECK(f.onlyError());

    f.request(1, Type::GroupJoin, "os");
    CHECK(f.sent.size() == 2);
    f.request(1, Type::GroupJoin, "os");
    CHECK(f.onlyError());
    f.request(1, Type::GroupAdd, "os", "vera");
    CHECK(f.sent.size() == 3);
    f.request(1, Type::GroupAdd, "os", "vera");
    CHECK(f.onlyError());
    f.request(1, Type::GroupAdd, "os", "nobody");
    CHECK(f.onlyError());

    f.request(0, Type::GroupSend, "os", "всем");
    CHECK(f.sent.size() == 3);
    for (int client = 0; client < 3; ++client) {
        CHECK(f.count(client, Type::GroupMessage) == 1);
    }

    f.request(1, Type::GroupLeave, "os");
    f.request(0, Type::GroupSend, "os", "без Бориса");
    CHECK(f.sent.size() == 2 && f.count(1, Type::GroupMessage) == 0);

    // Отключение убирает из группы, а пустая группа исчезает.
    f.sent.clear();
    f.messenger.disconnect(0);
    CHECK(f.sent.size() == 1 && f.count(2, Type::Info) == 1);
    f.request(2, Type::GroupLeave, "os");
    f.request(2, Type::GroupJoin, "os");
    CHECK(f.onlyError());
}

void testLongList() {
    Fixture f;
    for (int i = 0; i < kMaxClients; ++i) {
        f.request(i, Type::Login, std::string(28, 'x') + std::to_string(i));
    }
    f.request(0, Type::ListUsers);
    std::string all;
    for (const auto& [client, message] : f.sent) {
        all += getField(message.text);
    }
    CHECK(f.sent.size() > 1);
    for (int i = 0; i < kMaxClients; ++i) {
        CHECK(all.find(std::string(28, 'x') + std::to_string(i)) != std::string::npos);
    }
}

void testBrokenRequest() {
    // Клиент мог записать в общую память что угодно, в том числе строки без нуля.
    Fixture f;
    f.request(0, Type::Login, "anna");
    Message broken;
    std::memset(&broken, 'z', sizeof(broken));
    f.sent.clear();
    f.messenger.handle(0, broken);
    CHECK(f.onlyError());
    broken.type = Type::Direct;
    f.sent.clear();
    f.messenger.handle(0, broken);
    CHECK(f.onlyError());
}

}  // namespace

int main() {
    testLogin();
    testDirect();
    testGroups();
    testLongList();
    testBrokenRequest();
    std::cout << "test_messenger: OK\n";
}
