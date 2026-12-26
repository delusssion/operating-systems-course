#pragma once

#include <cstdlib>
#include <iostream>

// В отличие от assert работает и в сборке с NDEBUG.
#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) {                                                           \
            std::cerr << __FILE__ << ":" << __LINE__ << ": не выполнено: " #condition \
                      << std::endl;                                                   \
            std::exit(1);                                                             \
        }                                                                             \
    } while (false)
