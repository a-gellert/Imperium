#include "graph/graph.hpp"

#include <algorithm>
#include <queue>
#include <utility>

namespace sim::graph {

void Graph::resize(std::uint32_t node_count) { adjacency_.assign(node_count, {}); }

void Graph::add_edge(std::uint32_t from, std::uint32_t to, std::int32_t cost, std::uint16_t flags) {
    adjacency_[from].push_back(Edge{to, cost, flags});
}

void Graph::finalize() {
    for (auto& list : adjacency_) {
        std::stable_sort(list.begin(), list.end(), [](const Edge& a, const Edge& b) {
            if (a.to != b.to) return a.to < b.to;
            if (a.cost != b.cost) return a.cost < b.cost;
            return a.flags < b.flags;
        });
    }
}

ShortestPath dijkstra(const Graph& graph, std::uint32_t source, const EdgePredicate& passable, const EdgeCost& cost,
                      std::uint32_t target) {
    const std::uint32_t n = graph.node_count();
    ShortestPath out;
    out.dist.assign(n, kInfDist);
    out.parent.assign(n, kNoNode);
    if (source >= n) return out;

    using Item = std::pair<std::int64_t, std::uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
    out.dist[source] = 0;
    pq.push(Item{0, source});

    std::vector<char> settled(n, 0);
    while (!pq.empty()) {
        const auto [d, u] = pq.top();
        pq.pop();
        if (settled[u] || d != out.dist[u]) continue;
        settled[u] = 1;
        out.settled_order.push_back(u);
        if (u == target) break;

        for (const Edge& e : graph.edges_from(u)) {
            if (e.to >= n) continue;
            if (passable && !passable(u, e)) continue;
            if (e.cost < 0) continue;
            const std::int64_t step = cost ? cost(u, e) : static_cast<std::int64_t>(e.cost);
            if (step < 0) continue;
            if (d > kInfDist - step) continue;
            const std::int64_t nd = d + step;
            const std::uint32_t v = e.to;
            if (nd < out.dist[v] || (nd == out.dist[v] && (out.parent[v] == kNoNode || u < out.parent[v]))) {
                out.dist[v] = nd;
                out.parent[v] = u;
                pq.push(Item{nd, v});
            }
        }
    }
    return out;
}

std::vector<std::int32_t> bfs_depths(const Graph& graph, std::uint32_t source, std::int32_t max_edges,
                                     const EdgePredicate& passable) {
    const std::uint32_t n = graph.node_count();
    std::vector<std::int32_t> depth(n, -1);
    if (source >= n || max_edges < 0) return depth;

    std::vector<std::uint32_t> frontier;
    depth[source] = 0;
    frontier.push_back(source);
    for (std::int32_t d = 1; d <= max_edges; ++d) {
        std::vector<std::uint32_t> next;
        for (std::uint32_t u : frontier) {
            for (const Edge& e : graph.edges_from(u)) {
                if (e.to >= n) continue;
                if (depth[e.to] != -1) continue;
                if (passable && !passable(u, e)) continue;
                depth[e.to] = d;
                next.push_back(e.to);
            }
        }
        // Deterministic expansion order: ascending node ID.
        std::sort(next.begin(), next.end());
        frontier.swap(next);
        if (frontier.empty()) break;
    }
    return depth;
}

}  // namespace sim::graph
