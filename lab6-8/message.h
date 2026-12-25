#ifndef MESSAGE_H
#define MESSAGE_H

#include <string>
#include <vector>

typedef std::vector<std::string> Message;

bool sendMessage(void* socket, const Message& message);
bool receiveMessage(void* socket, Message& message);

#endif
