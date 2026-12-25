#ifndef UTILS_H
#define UTILS_H

#include <string>

extern bool verbose;

long long nowMs();
bool parseNumber(const std::string& text, int& number);
void printZmqError(const char* name);
void logEvent(const std::string& name, const std::string& text);

#endif
