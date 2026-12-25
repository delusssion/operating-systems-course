#include "message.h"

#include <zmq.h>

#include <cerrno>

bool sendMessage(void* socket, const Message& message) {
    for (size_t i = 0; i < message.size(); i++) {
        int flags = i + 1 < message.size() ? ZMQ_SNDMORE : 0;
        while (zmq_send(socket, message[i].data(), message[i].size(), flags) == -1) {
            if (errno != EINTR) {
                return false;
            }
        }
    }
    return true;
}

bool receiveMessage(void* socket, Message& message) {
    message.clear();
    int more = 1;
    while (more) {
        zmq_msg_t part;
        if (zmq_msg_init(&part) == -1) {
            return false;
        }
        while (zmq_msg_recv(&part, socket, 0) == -1) {
            if (errno != EINTR) {
                zmq_msg_close(&part);
                return false;
            }
        }
        message.emplace_back((const char*)zmq_msg_data(&part), zmq_msg_size(&part));
        more = zmq_msg_more(&part);
        zmq_msg_close(&part);
    }
    return true;
}
