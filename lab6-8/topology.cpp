#include "topology.h"

#include <vector>

bool Topology::exists(int id) const {
    return id == MANAGER_ID || nodes.count(id) > 0;
}

bool Topology::isAvailable(int id) const {
    while (id != MANAGER_ID) {
        auto it = nodes.find(id);
        if (it == nodes.end() || it->second.dead) {
            return false;
        }
        id = it->second.parent;
    }
    return true;
}

bool Topology::isInSubtree(int id, int root) const {
    while (id != root) {
        auto it = nodes.find(id);
        if (it == nodes.end()) {
            return false;
        }
        id = it->second.parent;
    }
    return true;
}

std::string Topology::path(int id) const {
    std::string result;
    while (id != MANAGER_ID) {
        std::string part = std::to_string(id);
        result = result.empty() ? part : part + " " + result;
        id = nodes.at(id).parent;
    }
    return result;
}

void Topology::add(int id, int parent, long long now) {
    nodes[id] = {parent, false, false, now};
}

void Topology::removeSubtree(int root) {
    std::vector<int> removed;
    for (auto& item : nodes) {
        if (isInSubtree(item.first, root)) {
            removed.push_back(item.first);
        }
    }
    for (int id : removed) {
        nodes.erase(id);
    }
}
