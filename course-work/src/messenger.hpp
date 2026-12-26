#pragma once

// Логика мессенджера: логины, личные сообщения, группы.
// Ничего не знает о способе связи, поэтому проверяется обычными модульными тестами.

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "protocol.hpp"

class Messenger {
public:
    using Send = std::function<void(int client, const Message&)>;

    explicit Messenger(Send send) : send_(std::move(send)) {}

    void handle(int client, const Message& request);
    // Освобождает логин и убирает пользователя из групп. Повторный вызов безвреден.
    void disconnect(int client);

private:
    using Members = std::set<std::string>;

    void login(int client, const std::string& name);
    void direct(int client, const std::string& from, const Message& request);
    void createGroup(int client, const std::string& user, const std::string& group);
    void joinGroup(int client, const std::string& user, const std::string& group);
    void addToGroup(int client, const std::string& user, const Message& request);
    void leaveGroup(int client, const std::string& user, const std::string& group);
    void groupSend(int client, const std::string& from, const Message& request);
    void listMembers(int client, const std::string& group);

    void info(int client, const std::string& text);
    void error(int client, const std::string& text);
    void notifyGroup(const Members& members, const std::string& group, const std::string& text);
    void sendList(int client, const std::string& title, const std::vector<std::string>& items);
    // Возвращает nullptr и отправляет клиенту ошибку, если группы нет.
    Members* findGroup(int client, const std::string& group);

    Send send_;
    std::map<int, std::string> logins_;
    std::map<std::string, int> clients_;
    std::map<std::string, Members> groups_;
};
