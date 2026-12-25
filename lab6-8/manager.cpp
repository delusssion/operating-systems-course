#include <signal.h>
#include <unistd.h>
#include <zmq.h>

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "children.h"
#include "message.h"
#include "topology.h"
#include "utils.h"

const int POLL_TIMEOUT = 100;
const int REQUEST_TIMEOUT = 5000;
const size_t MAX_TEXT_LENGTH = 100000000;

volatile sig_atomic_t interrupted = 0;

void onSignal(int) {
    interrupted = 1;
}

struct Request {
    std::string type;
    int id;
    int parent;
    long long deadline;
    bool answered;
};

struct Manager {
    Children children;
    Topology topology;
    std::map<int, Request> requests;
    int nextRequest = 1;
    int waitingRequest = 0;
    int heartbeat = 0;

    std::string input;
    size_t scanned = 0;
    bool inputClosed = false;
    bool finishing = false;
    int execLines = 0;
    std::string execId;
    std::string execText;

    bool interactive = false;
    bool promptShown = false;
};

void printLine(Manager& manager, const std::string& text) {
    if (manager.promptShown) {
        std::cout << "\r";
        manager.promptShown = false;
    }
    std::cout << text << std::endl;
}

std::string errorText(const Request& request, const std::string& text) {
    if (request.type == "exec") {
        return "Error:" + std::to_string(request.id) + ": " + text;
    }
    return "Error: " + text;
}

std::string unavailableText(const Request& request) {
    return errorText(request, request.type == "create" ? "Parent is unavailable" : "Node is unavailable");
}

void sendCommand(Manager& manager, const Message& message) {
    if (!message[0].empty()) {
        manager.children.route(message);
        return;
    }
    int id;
    if (!parseNumber(message[3], id)) {
        return;
    }
    if (message[1] == "create") {
        manager.children.create(id, message[2], manager.heartbeat);
    } else {
        manager.children.remove(id, message[2]);
    }
}

int addRequest(Manager& manager, const std::string& type, int id, int parent) {
    int requestId = manager.nextRequest++;
    manager.requests[requestId] = {type, id, parent, nowMs() + REQUEST_TIMEOUT, false};
    return requestId;
}

void finishRequest(Manager& manager, int requestId) {
    manager.requests.erase(requestId);
    if (manager.waitingRequest == requestId) {
        manager.waitingRequest = 0;
    }
}

void failRequests(Manager& manager) {
    std::vector<int> failed;
    for (auto& item : manager.requests) {
        Request& request = item.second;
        int target = request.type == "create" ? request.parent : request.id;
        if (!manager.topology.isAvailable(target)) {
            failed.push_back(item.first);
        }
    }
    for (int requestId : failed) {
        printLine(manager, unavailableText(manager.requests[requestId]));
        finishRequest(manager, requestId);
    }
}

void handleReply(Manager& manager, const Message& message) {
    int number;
    if (message.size() != 3 || !parseNumber(message[1], number)) {
        return;
    }
    const std::string& type = message[0];

    if (type == "beat") {
        auto it = manager.topology.nodes.find(number);
        if (it != manager.topology.nodes.end()) {
            it->second.lastBeat = nowMs();
            it->second.reported = false;
        }
        return;
    }
    if (type == "died") {
        auto it = manager.topology.nodes.find(number);
        if (it != manager.topology.nodes.end()) {
            it->second.dead = true;
            failRequests(manager);
        }
        return;
    }

    auto it = manager.requests.find(number);
    if (it == manager.requests.end()) {
        return;
    }
    Request request = it->second;

    if (type == "accepted") {
        it->second.answered = true;
        return;
    }
    finishRequest(manager, number);

    if (type == "created") {
        manager.topology.add(request.id, request.parent, nowMs());
        printLine(manager, "Ok: " + message[2]);
    } else if (type == "removed") {
        manager.topology.removeSubtree(request.id);
        printLine(manager, "Ok");
        failRequests(manager);
    } else if (type == "result") {
        printLine(manager, "Ok:" + std::to_string(request.id) + ": " + message[2]);
    } else if (type == "error") {
        printLine(manager, errorText(request, message[2]));
    } else if (type == "unavailable") {
        printLine(manager, unavailableText(request));
    }
}

void commandCreate(Manager& manager, const std::vector<std::string>& words) {
    int id;
    int parent = MANAGER_ID;
    if (words.size() < 2 || words.size() > 3 || !parseNumber(words[1], id) || id < 0 ||
        (words.size() == 3 && !parseNumber(words[2], parent))) {
        printLine(manager, "Error: Usage: create id [parent], id is a non-negative integer");
        return;
    }
    if (manager.topology.exists(id)) {
        printLine(manager, "Error: Already exists");
        return;
    }
    if (!manager.topology.exists(parent)) {
        printLine(manager, "Error: Parent not found");
        return;
    }
    if (!manager.topology.isAvailable(parent)) {
        printLine(manager, "Error: Parent is unavailable");
        return;
    }
    int requestId = addRequest(manager, "create", id, parent);
    manager.waitingRequest = requestId;
    sendCommand(manager, {manager.topology.path(parent), "create", std::to_string(requestId),
                          std::to_string(id), std::to_string(manager.heartbeat)});
}

void commandRemove(Manager& manager, const std::vector<std::string>& words) {
    int id;
    if (words.size() != 2 || !parseNumber(words[1], id)) {
        printLine(manager, "Error: Usage: remove id");
        return;
    }
    if (id == MANAGER_ID || !manager.topology.exists(id)) {
        printLine(manager, "Error: Not found");
        return;
    }
    if (!manager.topology.isAvailable(id)) {
        printLine(manager, "Error: Node is unavailable");
        return;
    }
    int parent = manager.topology.nodes[id].parent;
    int requestId = addRequest(manager, "remove", id, parent);
    manager.waitingRequest = requestId;
    sendCommand(manager, {manager.topology.path(parent), "remove", std::to_string(requestId),
                          std::to_string(id)});
}

bool isCorrectText(const std::string& text) {
    if (text.empty() || text.size() > MAX_TEXT_LENGTH) {
        return false;
    }
    for (char c : text) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

void commandExec(Manager& manager, const std::string& text, const std::string& pattern) {
    int id;
    std::string prefix = "Error:" + manager.execId + ": ";
    if (!parseNumber(manager.execId, id) || id == MANAGER_ID || !manager.topology.exists(id)) {
        printLine(manager, prefix + "Not found");
        return;
    }
    if (!manager.topology.isAvailable(id)) {
        printLine(manager, prefix + "Node is unavailable");
        return;
    }
    if (!isCorrectText(text) || !isCorrectText(pattern)) {
        printLine(manager, prefix + "Text and pattern must contain only A-Z, a-z, 0-9");
        return;
    }
    int requestId = addRequest(manager, "exec", id, manager.topology.nodes[id].parent);
    sendCommand(manager, {manager.topology.path(id), "exec", std::to_string(requestId), text, pattern});
}

void commandHeartbit(Manager& manager, const std::vector<std::string>& words) {
    int time;
    if (words.size() != 2 || !parseNumber(words[1], time) || time <= 0) {
        printLine(manager, "Error: Usage: heartbit time, time is a positive integer");
        return;
    }
    manager.heartbeat = time;
    for (auto& item : manager.topology.nodes) {
        item.second.lastBeat = nowMs();
        item.second.reported = false;
        if (manager.topology.isAvailable(item.first)) {
            sendCommand(manager, {manager.topology.path(item.first), "heartbit", "0", std::to_string(time)});
        }
    }
    printLine(manager, "Ok");
}

void handleLine(Manager& manager, std::string line) {
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }

    if (manager.execLines == 2) {
        manager.execText = line;
        manager.execLines = 1;
        return;
    }
    if (manager.execLines == 1) {
        manager.execLines = 0;
        commandExec(manager, manager.execText, line);
        manager.execText.clear();
        manager.execText.shrink_to_fit();
        return;
    }

    std::vector<std::string> words;
    std::istringstream stream(line);
    std::string word;
    while (stream >> word) {
        words.push_back(word);
    }
    if (words.empty()) {
        return;
    }

    if (words[0] == "create") {
        commandCreate(manager, words);
    } else if (words[0] == "remove") {
        commandRemove(manager, words);
    } else if (words[0] == "exec") {
        if (words.size() != 2) {
            printLine(manager, "Error: Usage: exec id, then text and pattern on separate lines");
            return;
        }
        manager.execId = words[1];
        manager.execLines = 2;
    } else if (words[0] == "heartbit") {
        commandHeartbit(manager, words);
    } else if (words[0] == "exit") {
        manager.finishing = true;
    } else {
        printLine(manager, "Error: Unknown command");
    }
}

bool nextLine(Manager& manager, std::string& line) {
    size_t end = manager.input.find('\n', manager.scanned);
    if (end == std::string::npos) {
        manager.scanned = manager.input.size();
        if (!manager.inputClosed || manager.input.empty()) {
            return false;
        }
        line = manager.input;
        manager.input.clear();
        manager.scanned = 0;
        return true;
    }
    line = manager.input.substr(0, end);
    manager.input.erase(0, end + 1);
    manager.scanned = 0;
    return true;
}

void readInput(Manager& manager) {
    char buffer[65536];
    ssize_t count = read(STDIN_FILENO, buffer, sizeof(buffer));
    if (count == -1) {
        if (errno != EINTR) {
            perror("read");
            manager.inputClosed = true;
        }
        return;
    }
    if (count == 0) {
        manager.inputClosed = true;
        return;
    }
    manager.input.append(buffer, count);
}

void checkTimeouts(Manager& manager) {
    long long now = nowMs();
    for (auto& item : manager.requests) {
        Request& request = item.second;
        if (!request.answered && now > request.deadline) {
            request.answered = true;
            printLine(manager, unavailableText(request));
            if (manager.waitingRequest == item.first) {
                manager.waitingRequest = 0;
            }
        }
    }

    if (manager.heartbeat == 0) {
        return;
    }
    auto waiting = manager.requests.find(manager.waitingRequest);
    bool removing = waiting != manager.requests.end() && waiting->second.type == "remove";
    for (auto& item : manager.topology.nodes) {
        NodeInfo& node = item.second;
        if (removing && manager.topology.isInSubtree(item.first, waiting->second.id)) {
            continue;
        }
        if (!node.reported && now - node.lastBeat > 4LL * manager.heartbeat) {
            node.reported = true;
            printLine(manager, "Heartbit: node " + std::to_string(item.first) + " is unavailable now");
        }
    }
}

bool hasActiveRequests(const Manager& manager) {
    for (auto& item : manager.requests) {
        if (item.second.type != "exec" || item.second.answered || nowMs() <= item.second.deadline) {
            return true;
        }
    }
    return false;
}

void runManager(Manager& manager) {
    while (!interrupted) {
        std::string line;
        while (!manager.finishing && manager.waitingRequest == 0 && nextLine(manager, line)) {
            manager.promptShown = false;
            handleLine(manager, line);
        }
        if (manager.inputClosed && manager.input.empty()) {
            manager.finishing = true;
        }
        if (manager.finishing && !hasActiveRequests(manager)) {
            break;
        }
        bool readMore = !manager.finishing && !manager.inputClosed && manager.waitingRequest == 0;
        if (manager.interactive && readMore && !manager.promptShown) {
            std::cout << "> " << std::flush;
            manager.promptShown = true;
        }

        zmq_pollitem_t items[] = {
            {manager.children.getSocket(), 0, ZMQ_POLLIN, 0},
            {NULL, STDIN_FILENO, ZMQ_POLLIN, 0},
        };
        if (zmq_poll(items, readMore ? 2 : 1, POLL_TIMEOUT) == -1) {
            if (errno == EINTR) {
                continue;
            }
            printZmqError("zmq_poll");
            break;
        }
        if (items[0].revents & ZMQ_POLLIN) {
            manager.children.receive();
        }
        if (readMore && items[1].revents != 0) {
            readInput(manager);
        }
        manager.children.reap();
        checkTimeouts(manager);
    }
}

int main(int argc, char* argv[]) {
    if (argc == 2 && strcmp(argv[1], "-v") == 0) {
        verbose = true;
    } else if (argc != 1) {
        std::cerr << "usage: " << argv[0] << " [-v]" << std::endl;
        return 1;
    }

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = onSignal;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) == -1 || sigaction(SIGTERM, &action, NULL) == -1) {
        perror("sigaction");
        return 1;
    }

    void* context = zmq_ctx_new();
    if (context == NULL) {
        printZmqError("zmq_ctx_new");
        return 1;
    }

    Manager manager;
    manager.interactive = isatty(STDIN_FILENO);
    if (!manager.children.open(context, [&manager](const Message& message) { handleReply(manager, message); })) {
        zmq_ctx_term(context);
        return 1;
    }

    logEvent("manager", "started");
    runManager(manager);
    manager.children.stopAll(STOP_TIMEOUT);
    manager.children.close();
    zmq_ctx_term(context);
    logEvent("manager", "finished");
    return 0;
}
