CXX = c++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -pthread
LDLIBS = -lzmq

BREW_PREFIX = $(shell brew --prefix 2>/dev/null)
ifneq ($(BREW_PREFIX),)
CXXFLAGS += -I$(BREW_PREFIX)/include
LDFLAGS += -L$(BREW_PREFIX)/lib
endif

COMMON = message.o utils.o children.o

all: manager node

manager: manager.o topology.o $(COMMON)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o manager manager.o topology.o $(COMMON) $(LDLIBS)

node: node.o search.o $(COMMON)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o node node.o search.o $(COMMON) $(LDLIBS)

%.o: %.cpp message.h utils.h children.h search.h topology.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

clean:
	rm -f manager node *.o
