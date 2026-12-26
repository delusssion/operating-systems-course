#include "messenger.hpp"

#include <ctime>

namespace {

bool validName(const std::string& name) {
    if (name.empty() || name.size() >= kNameSize) {
        return false;
    }
    for (const unsigned char c : name) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                        (c >= 'A' && c <= 'Z') || c == '_' || c == '-' || c >= 0x80;
        if (!ok) {
            return false;
        }
    }
    return true;
}

// Управляющие символы могли бы испортить терминал получателя.
std::string cleanText(std::string text) {
    for (char& c : text) {
        const auto code = static_cast<unsigned char>(c);
        if (code < 0x20 || code == 0x7F) {
            c = ' ';
        }
    }
    return text;
}

Message chatMessage(Type type, const std::string& from, const std::string& target,
                    const std::string& text) {
    Message message = makeMessage(type, target, text);
    setField(message.from, from);
    message.time = std::time(nullptr);
    return message;
}

}  // namespace

void Messenger::handle(int client, const Message& request) {
    const std::string target = getField(request.target);
    if (request.type == Type::Login) {
        login(client, target);
        return;
    }
    const auto found = logins_.find(client);
    if (found == logins_.end()) {
        error(client, "Сначала нужно войти");
        return;
    }
    const std::string user = found->second;

    switch (request.type) {
        case Type::Direct:
            direct(client, user, request);
            break;
        case Type::GroupCreate:
            createGroup(client, user, target);
            break;
        case Type::GroupJoin:
            joinGroup(client, user, target);
            break;
        case Type::GroupAdd:
            addToGroup(client, user, request);
            break;
        case Type::GroupLeave:
            leaveGroup(client, user, target);
            break;
        case Type::GroupSend:
            groupSend(client, user, request);
            break;
        case Type::ListUsers: {
            std::vector<std::string> names;
            for (const auto& [name, id] : clients_) {
                names.push_back(name);
            }
            sendList(client, "В сети", names);
            break;
        }
        case Type::ListGroups: {
            std::vector<std::string> names;
            for (const auto& [name, members] : groups_) {
                names.push_back(name + (members.count(user) != 0 ? "*" : "") + " (" +
                                std::to_string(members.size()) + ")");
            }
            sendList(client, "Группы (* — вы участник)", names);
            break;
        }
        case Type::ListMembers:
            listMembers(client, target);
            break;
        case Type::Quit:
            disconnect(client);
            send_(client, makeMessage(Type::Bye));
            break;
        default:
            error(client, "Неизвестный запрос");
    }
}

void Messenger::disconnect(int client) {
    const auto found = logins_.find(client);
    if (found == logins_.end()) {
        return;
    }
    const std::string user = found->second;
    logins_.erase(found);
    clients_.erase(user);
    for (auto it = groups_.begin(); it != groups_.end();) {
        Members& members = it->second;
        if (members.erase(user) != 0) {
            notifyGroup(members, it->first, user + " отключился(-ась)");
        }
        it = members.empty() ? groups_.erase(it) : std::next(it);
    }
}

void Messenger::login(int client, const std::string& name) {
    if (logins_.count(client) != 0) {
        error(client, "Вход уже выполнен");
    } else if (!validName(name)) {
        error(client, "Логин: до 31 байта, буквы, цифры, '_' и '-'");
    } else if (clients_.count(name) != 0) {
        error(client, "Логин " + name + " уже занят");
    } else {
        logins_[client] = name;
        clients_[name] = client;
        send_(client, makeMessage(Type::LoginOk, name));
    }
}

void Messenger::direct(int client, const std::string& from, const Message& request) {
    const std::string to = getField(request.target);
    const std::string text = cleanText(getField(request.text));
    const auto receiver = clients_.find(to);
    if (receiver == clients_.end()) {
        error(client, "Пользователь " + to + " не в сети");
        return;
    }
    if (text.empty()) {
        error(client, "Пустое сообщение");
        return;
    }
    const Message message = chatMessage(Type::DirectMessage, from, to, text);
    send_(receiver->second, message);
    if (receiver->second != client) {
        send_(client, message);  // копия отправителю — подтверждение доставки
    }
}

void Messenger::createGroup(int client, const std::string& user, const std::string& group) {
    if (!validName(group)) {
        error(client, "Имя группы: до 31 байта, буквы, цифры, '_' и '-'");
    } else if (!groups_.emplace(group, Members{user}).second) {
        error(client, "Группа " + group + " уже существует");
    } else {
        info(client, "Группа " + group + " создана");
    }
}

void Messenger::joinGroup(int client, const std::string& user, const std::string& group) {
    Members* members = findGroup(client, group);
    if (members == nullptr) {
        return;
    }
    if (!members->insert(user).second) {
        error(client, "Вы уже в группе " + group);
        return;
    }
    notifyGroup(*members, group, user + " теперь в группе");
}

void Messenger::addToGroup(int client, const std::string& user, const Message& request) {
    const std::string group = getField(request.target);
    const std::string added = getField(request.text);
    Members* members = findGroup(client, group);
    if (members == nullptr) {
        return;
    }
    if (members->count(user) == 0) {
        error(client, "Вы не состоите в группе " + group);
    } else if (clients_.count(added) == 0) {
        error(client, "Пользователь " + added + " не в сети");
    } else if (!members->insert(added).second) {
        error(client, added + " уже в группе " + group);
    } else {
        notifyGroup(*members, group, added + " теперь в группе (добавил(а) " + user + ")");
    }
}

void Messenger::leaveGroup(int client, const std::string& user, const std::string& group) {
    Members* members = findGroup(client, group);
    if (members == nullptr) {
        return;
    }
    if (members->erase(user) == 0) {
        error(client, "Вы не состоите в группе " + group);
        return;
    }
    info(client, "Вы вышли из группы " + group);
    notifyGroup(*members, group, user + " больше не в группе");
    if (members->empty()) {
        groups_.erase(group);
    }
}

void Messenger::groupSend(int client, const std::string& from, const Message& request) {
    const std::string group = getField(request.target);
    const std::string text = cleanText(getField(request.text));
    const Members* members = findGroup(client, group);
    if (members == nullptr) {
        return;
    }
    if (members->count(from) == 0) {
        error(client, "Вы не состоите в группе " + group);
        return;
    }
    if (text.empty()) {
        error(client, "Пустое сообщение");
        return;
    }
    const Message message = chatMessage(Type::GroupMessage, from, group, text);
    for (const auto& member : *members) {
        send_(clients_.at(member), message);
    }
}

void Messenger::listMembers(int client, const std::string& group) {
    if (const Members* members = findGroup(client, group)) {
        sendList(client, "Участники " + group, {members->begin(), members->end()});
    }
}

void Messenger::info(int client, const std::string& text) {
    send_(client, makeMessage(Type::Info, "", text));
}

void Messenger::error(int client, const std::string& text) {
    send_(client, makeMessage(Type::Error, "", text));
}

void Messenger::notifyGroup(const Members& members, const std::string& group,
                            const std::string& text) {
    for (const auto& member : members) {
        info(clients_.at(member), "[" + group + "] " + text);
    }
}

// Длинный список не помещается в одно сообщение, поэтому делится на несколько.
void Messenger::sendList(int client, const std::string& title,
                         const std::vector<std::string>& items) {
    std::string line = title + ":";
    if (items.empty()) {
        line += " пусто";
    }
    for (const auto& item : items) {
        if (line.size() + item.size() + 1 >= kTextSize) {
            info(client, line);
            line = "...";
        }
        line += " " + item;
    }
    info(client, line);
}

Messenger::Members* Messenger::findGroup(int client, const std::string& group) {
    const auto found = groups_.find(group);
    if (found == groups_.end()) {
        error(client, "Группы " + group + " нет");
        return nullptr;
    }
    return &found->second;
}
