#pragma once
// Engine-neutral graph utilities: deterministic Dijkstra and bounded BFS.
// The caller supplies passability and cost (season, contracts, roads, winter).

#include <cstdint>
#include <functional>
#include <limits>
#include <vector>

namespace sim::graph {

constexpr std::uint32_t kNoNode = 0xFFFFFFFFu;
constexpr std::int64_t kInfDist = std::numeric_limits<std::int64_t>::max() / 4;

struct Edge {
    std::uint32_t to = 0;
    std::int32_t cost = 0;
    std::uint16_t flags = 0;
};

class Graph {
public:
    Graph() = default;
    explicit Graph(std::uint32_t node_count) : adjacency_(node_count) {}

    void resize(std::uint32_t node_count);
    void add_edge(std::uint32_t from, std::uint32_t to, std::int32_t cost, std::uint16_t flags = 0);
    // Sorts each adjacency list by target ID so traversal order is canonical.
    void finalize();

    std::uint32_t node_count() const { return static_cast<std::uint32_t>(adjacency_.size()); }
    const std::vector<Edge>& edges_from(std::uint32_t node) const { return adjacency_[node]; }

private:
    std::vector<std::vector<Edge>> adjacency_;
};

using EdgePredicate = std::function<bool(std::uint32_t from, const Edge& edge)>;
using EdgeCost = std::function<std::int64_t(std::uint32_t from, const Edge& edge)>;

struct ShortestPath {
    std::vector<std::int64_t> dist;
    std::vector<std::uint32_t> parent;
    std::vector<std::uint32_t> settled_order;
};

// Dijkstra with deterministic tie-breaking: on equal distance the smaller
// predecessor ID wins; the priority queue orders by (distance, node).
// Stops early when `target` is settled (pass kNoNode to compute all routes).
ShortestPath dijkstra(const Graph& graph, std::uint32_t source, const EdgePredicate& passable, const EdgeCost& cost,
                      std::uint32_t target = kNoNode);

// Breadth-first search limited by number of edges. Returns depth per node, or -1
// when unreachable within the limit. Nodes are visited in ascending ID order.
std::vector<std::int32_t> bfs_depths(const Graph& graph, std::uint32_t source, std::int32_t max_edges,
                                     const EdgePredicate& passable);

}  // namespace sim::graph
