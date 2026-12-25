#ifndef CHILDREN_H
#define CHILDREN_H

#include <sys/types.h>

#include <functional>
#include <map>
#include <string>

#include "message.h"

const int STOP_TIMEOUT = 3000;

struct Child {
    pid_t pid;
    bool connected;
    std::string createRequest;
    std::string removeRequest;
    long long killTime;
};

class Children {
public:
    bool open(void* context, std::function<void(const Message&)> replyFunc);
    void close();
    void* getSocket();

    void create(int id, const std::string& requestId, int heartbeat);
    void remove(int id, const std::string& requestId);
    void route(Message message);
    void receive();
    void reap();
    void stopAll(int timeout);

private:
    void* socket = NULL;
    std::string endpoint;
    std::map<int, Child> children;
    std::function<void(const Message&)> reply;
};

#endif
