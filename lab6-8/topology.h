#ifndef TOPOLOGY_H
#define TOPOLOGY_H

#include <map>
#include <string>

const int MANAGER_ID = -1;

struct NodeInfo {
    int parent;
    bool dead;
    bool reported;
    long long lastBeat;
};

class Topology {
public:
    std::map<int, NodeInfo> nodes;

    bool exists(int id) const;
    bool isAvailable(int id) const;
    bool isInSubtree(int id, int root) const;
    std::string path(int id) const;
    void add(int id, int parent, long long now);
    void removeSubtree(int root);
};

#endif
