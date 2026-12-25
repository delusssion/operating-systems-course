#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include <zmq.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>

#include "children.h"
#include "message.h"
#include "search.h"
#include "utils.h"

const char* WORKER_ADDRESS = "inproc://worker";
const int POLL_TIMEOUT = 100;
const int LINGER_TIMEOUT = 500;

struct WorkerData {
    void* context;
    std::string name;
    std::atomic<bool> stopping;
};

void* workerThread(void* arg) {
    WorkerData* data = (WorkerData*)arg;
    void* socket = zmq_socket(data->context, ZMQ_PAIR);
    int zero = 0;
    if (socket == NULL || zmq_setsockopt(socket, ZMQ_LINGER, &zero, sizeof(zero)) == -1 ||
        zmq_connect(socket, WORKER_ADDRESS) == -1) {
        printZmqError("worker socket");
        if (socket != NULL) {
            zmq_close(socket);
        }
        return NULL;
    }

    Message task;
    while (receiveMessage(socket, task)) {
        if (data->stopping || task.size() != 3) {
            break;
        }
        Message answer;
        logEvent(data->name, "search started, text length " + std::to_string(task[1].size()));
        try {
            answer = {"result", task[0], findPattern(task[1], task[2])};
        } catch (const std::bad_alloc&) {
            answer = {"error", task[0], "Not enough memory"};
        }
        logEvent(data->name, "search finished");
        if (!sendMessage(socket, answer)) {
            printZmqError("send from worker");
            break;
        }
    }
    zmq_close(socket);
    return NULL;
}

struct Node {
    int id;
    pid_t parentPid;
    int heartbeat;
    long long nextBeat;
    bool running;
    int stopTimeout;
    void* parentSocket;
    void* workerSocket;
    Children children;
};

void sendToParent(Node& node, const Message& message) {
    if (!sendMessage(node.parentSocket, message)) {
        printZmqError("send to parent");
    }
}

void handleCommand(Node& node, const Message& message) {
    if (message.size() < 3) {
        return;
    }
    if (!message[0].empty()) {
        node.children.route(message);
        return;
    }

    const std::string& type = message[1];
    const std::string& requestId = message[2];
    int number = 0;

    if (type == "create" && message.size() == 5 && parseNumber(message[3], number)) {
        int heartbeat = 0;
        parseNumber(message[4], heartbeat);
        node.children.create(number, requestId, heartbeat);
    } else if (type == "remove" && message.size() == 4 && parseNumber(message[3], number)) {
        node.children.remove(number, requestId);
    } else if (type == "exec" && message.size() == 5) {
        sendToParent(node, {"accepted", requestId, ""});
        if (!sendMessage(node.workerSocket, {requestId, message[3], message[4]})) {
            sendToParent(node, {"error", requestId, "Cannot start search"});
        }
    } else if (type == "heartbit" && message.size() == 4 && parseNumber(message[3], number)) {
        node.heartbeat = number;
        node.nextBeat = nowMs();
    } else if (type == "stop" && message.size() == 4 && parseNumber(message[3], number)) {
        node.stopTimeout = number;
        node.running = false;
    }
}

void runNode(Node& node) {
    sendToParent(node, {"hello", std::to_string(node.id), ""});

    while (node.running && getppid() == node.parentPid) {
        int timeout = POLL_TIMEOUT;
        if (node.heartbeat > 0) {
            long long now = nowMs();
            if (now >= node.nextBeat) {
                sendToParent(node, {"beat", std::to_string(node.id), ""});
                node.nextBeat = now + node.heartbeat;
            }
            timeout = std::min((long long)timeout, node.nextBeat - now);
        }

        zmq_pollitem_t items[] = {
            {node.parentSocket, 0, ZMQ_POLLIN, 0},
            {node.children.getSocket(), 0, ZMQ_POLLIN, 0},
            {node.workerSocket, 0, ZMQ_POLLIN, 0},
        };
        if (zmq_poll(items, 3, timeout) == -1) {
            if (errno == EINTR) {
                continue;
            }
            printZmqError("zmq_poll");
            break;
        }

        Message message;
        if (items[2].revents & ZMQ_POLLIN && receiveMessage(node.workerSocket, message)) {
            sendToParent(node, message);
        }
        if (items[1].revents & ZMQ_POLLIN) {
            node.children.receive();
        }
        if (items[0].revents & ZMQ_POLLIN && receiveMessage(node.parentSocket, message)) {
            handleCommand(node, message);
        }
        node.children.reap();
    }
}

bool openSockets(Node& node, void* context, const char* endpoint) {
    node.parentSocket = zmq_socket(context, ZMQ_DEALER);
    node.workerSocket = zmq_socket(context, ZMQ_PAIR);
    if (node.parentSocket == NULL || node.workerSocket == NULL) {
        printZmqError("zmq_socket");
        return false;
    }

    std::string identity = std::to_string(node.id);
    int zero = 0;
    int linger = LINGER_TIMEOUT;
    if (zmq_setsockopt(node.parentSocket, ZMQ_IDENTITY, identity.data(), identity.size()) == -1 ||
        zmq_setsockopt(node.parentSocket, ZMQ_SNDHWM, &zero, sizeof(zero)) == -1 ||
        zmq_setsockopt(node.parentSocket, ZMQ_RCVHWM, &zero, sizeof(zero)) == -1 ||
        zmq_setsockopt(node.parentSocket, ZMQ_LINGER, &linger, sizeof(linger)) == -1 ||
        zmq_setsockopt(node.workerSocket, ZMQ_SNDHWM, &zero, sizeof(zero)) == -1 ||
        zmq_setsockopt(node.workerSocket, ZMQ_RCVHWM, &zero, sizeof(zero)) == -1 ||
        zmq_setsockopt(node.workerSocket, ZMQ_LINGER, &zero, sizeof(zero)) == -1 ||
        zmq_bind(node.workerSocket, WORKER_ADDRESS) == -1 ||
        zmq_connect(node.parentSocket, endpoint) == -1) {
        printZmqError("node sockets");
        return false;
    }
    return node.children.open(context, [&node](const Message& message) { sendToParent(node, message); });
}

void closeSockets(Node& node) {
    node.children.close();
    if (node.workerSocket != NULL) {
        zmq_close(node.workerSocket);
    }
    if (node.parentSocket != NULL) {
        zmq_close(node.parentSocket);
    }
}

int main(int argc, char* argv[]) {
    signal(SIGINT, SIG_IGN);

    Node node;
    int parentPid;
    if (argc != 6 || !parseNumber(argv[1], node.id) || !parseNumber(argv[3], parentPid) ||
        !parseNumber(argv[4], node.heartbeat)) {
        fprintf(stderr, "usage: node <id> <endpoint> <parent pid> <heartbeat> <verbose>\n");
        return 1;
    }
    verbose = strcmp(argv[5], "1") == 0;
    node.parentPid = parentPid;
    node.nextBeat = 0;
    node.running = true;
    node.stopTimeout = STOP_TIMEOUT;
    node.parentSocket = NULL;
    node.workerSocket = NULL;

    void* context = zmq_ctx_new();
    if (context == NULL) {
        printZmqError("zmq_ctx_new");
        return 1;
    }
    if (!openSockets(node, context, argv[2])) {
        closeSockets(node);
        zmq_ctx_term(context);
        return 1;
    }

    WorkerData workerData;
    workerData.context = context;
    workerData.name = "node " + std::to_string(node.id);
    workerData.stopping = false;
    pthread_t worker;
    int err = pthread_create(&worker, NULL, workerThread, &workerData);
    if (err != 0) {
        fprintf(stderr, "pthread_create: %s\n", strerror(err));
        closeSockets(node);
        zmq_ctx_term(context);
        return 1;
    }

    logEvent(workerData.name, "started");
    runNode(node);
    node.children.stopAll(node.stopTimeout);

    workerData.stopping = true;
    sendMessage(node.workerSocket, {"stop"});
    err = pthread_join(worker, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_join: %s\n", strerror(err));
    }
    closeSockets(node);
    zmq_ctx_term(context);
    logEvent(workerData.name, "finished");
    return 0;
}
