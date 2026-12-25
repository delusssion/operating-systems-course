#include "children.h"

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zmq.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include "utils.h"

const int STOP_TIMEOUT_STEP = 500;
const int MIN_STOP_TIMEOUT = 100;

Message stopMessage(int id, int timeout) {
    int childTimeout = std::max(timeout - STOP_TIMEOUT_STEP, MIN_STOP_TIMEOUT);
    return {std::to_string(id), "", "stop", "0", std::to_string(childTimeout)};
}

bool Children::open(void* context, std::function<void(const Message&)> replyFunc) {
    reply = replyFunc;
    socket = zmq_socket(context, ZMQ_ROUTER);
    if (socket == NULL) {
        printZmqError("zmq_socket");
        return false;
    }

    int on = 1;
    int zero = 0;
    char address[256];
    size_t addressSize = sizeof(address);
    if (zmq_setsockopt(socket, ZMQ_ROUTER_MANDATORY, &on, sizeof(on)) == -1 ||
        zmq_setsockopt(socket, ZMQ_ROUTER_HANDOVER, &on, sizeof(on)) == -1 ||
        zmq_setsockopt(socket, ZMQ_SNDHWM, &zero, sizeof(zero)) == -1 ||
        zmq_setsockopt(socket, ZMQ_RCVHWM, &zero, sizeof(zero)) == -1 ||
        zmq_setsockopt(socket, ZMQ_LINGER, &zero, sizeof(zero)) == -1 ||
        zmq_bind(socket, "tcp://127.0.0.1:*") == -1 ||
        zmq_getsockopt(socket, ZMQ_LAST_ENDPOINT, address, &addressSize) == -1) {
        printZmqError("children socket");
        close();
        return false;
    }
    endpoint = address;
    return true;
}

void Children::close() {
    if (socket != NULL && zmq_close(socket) == -1) {
        printZmqError("zmq_close");
    }
    socket = NULL;
}

void* Children::getSocket() {
    return socket;
}

void Children::create(int id, const std::string& requestId, int heartbeat) {
    if (children.count(id) > 0) {
        reply({"error", requestId, "Already exists"});
        return;
    }

    std::string idText = std::to_string(id);
    std::string parentPid = std::to_string(getpid());
    std::string heartbeatText = std::to_string(heartbeat);
    const char* verboseText = verbose ? "1" : "0";

    pid_t pid = fork();
    if (pid == -1) {
        reply({"error", requestId, std::string("fork: ") + strerror(errno)});
        return;
    }
    if (pid == 0) {
        execl("./node", "node", idText.c_str(), endpoint.c_str(), parentPid.c_str(),
              heartbeatText.c_str(), verboseText, (char*)NULL);
        perror("execl ./node");
        _exit(1);
    }
    children[id] = {pid, false, requestId, "", 0};
}

void Children::remove(int id, const std::string& requestId) {
    auto it = children.find(id);
    if (it == children.end() || !sendMessage(socket, stopMessage(id, STOP_TIMEOUT))) {
        reply({"unavailable", requestId, ""});
        return;
    }
    it->second.removeRequest = requestId;
    it->second.killTime = nowMs() + STOP_TIMEOUT;
}

void Children::route(Message message) {
    std::string path = message[0];
    size_t space = path.find(' ');
    std::string next = path.substr(0, space);
    message[0] = space == std::string::npos ? "" : path.substr(space + 1);
    std::string requestId = message[2];

    message.insert(message.begin(), next);
    if (!sendMessage(socket, message)) {
        reply({"unavailable", requestId, ""});
    }
}

void Children::receive() {
    Message message;
    if (!receiveMessage(socket, message)) {
        printZmqError("receive from child");
        return;
    }
    if (message.size() != 4) {
        return;
    }

    int id;
    if (message[1] == "hello") {
        if (parseNumber(message[0], id) && children.count(id) > 0) {
            Child& child = children[id];
            child.connected = true;
            reply({"created", child.createRequest, std::to_string(child.pid)});
        }
        return;
    }
    message.erase(message.begin());
    reply(message);
}

void Children::reap() {
    for (auto it = children.begin(); it != children.end();) {
        int id = it->first;
        Child child = it->second;

        if (!child.removeRequest.empty() && nowMs() > child.killTime) {
            if (kill(child.pid, SIGKILL) == -1 && errno != ESRCH) {
                perror("kill");
            }
        }

        pid_t result = waitpid(child.pid, NULL, WNOHANG);
        if (result == 0 || (result == -1 && errno == EINTR)) {
            it++;
            continue;
        }
        if (result == -1) {
            perror("waitpid");
        }

        it = children.erase(it);
        if (!child.removeRequest.empty()) {
            reply({"removed", child.removeRequest, ""});
        } else if (!child.connected) {
            reply({"error", child.createRequest, "Cannot start node"});
        } else {
            reply({"died", std::to_string(id), ""});
        }
    }
}

void Children::stopAll(int timeout) {
    long long deadline = nowMs() + timeout;
    for (auto& item : children) {
        if (!sendMessage(socket, stopMessage(item.first, timeout))) {
            kill(item.second.pid, SIGTERM);
        }
    }

    bool killed = false;
    while (!children.empty()) {
        if (!killed && nowMs() > deadline) {
            for (auto& item : children) {
                kill(item.second.pid, SIGKILL);
            }
            killed = true;
        }
        for (auto it = children.begin(); it != children.end();) {
            pid_t result = waitpid(it->second.pid, NULL, WNOHANG);
            if (result == 0 || (result == -1 && errno == EINTR)) {
                it++;
            } else {
                it = children.erase(it);
            }
        }
        if (!children.empty()) {
            usleep(5000);
        }
    }
}
