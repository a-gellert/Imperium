#include "foundation/test.hpp"
#include "graph/graph.hpp"

using namespace sim::graph;

namespace {
Graph make_diamond() {
    // 0 -> 1 -> 3 and 0 -> 2 -> 3, equal totals. Smaller predecessor (1) must win.
    Graph g(4);
    g.add_edge(0, 1, 1, 0);
    g.add_edge(0, 2, 1, 0);
    g.add_edge(2, 3, 1, 0);
    g.add_edge(1, 3, 1, 0);
    g.finalize();
    return g;
}
}  // namespace

SIM_TEST(dijkstra_tie_break_prefers_smaller_predecessor) {
    const ShortestPath p = dijkstra(make_diamond(), 0, nullptr, nullptr);
    SIM_CHECK_EQ(p.dist[3], 2LL);
    SIM_CHECK_EQ(p.parent[3], 1U);
    SIM_CHECK_EQ(p.settled_order.size(), 4U);
    // Ordering is by (distance, node): 0, then 1, then 2, then 3.
    SIM_CHECK_EQ(p.settled_order[0], 0U);
    SIM_CHECK_EQ(p.settled_order[1], 1U);
    SIM_CHECK_EQ(p.settled_order[2], 2U);
    SIM_CHECK_EQ(p.settled_order[3], 3U);
}

SIM_TEST(dijkstra_respects_passability_and_custom_cost) {
    Graph g(5);
    g.add_edge(0, 1, 1, 0);
    g.add_edge(1, 4, 1, 0);
    g.add_edge(0, 2, 2, 0);
    g.add_edge(2, 4, 2, 0);
    g.add_edge(0, 3, 10, 0);
    g.add_edge(3, 4, 1, 0);
    g.finalize();
    const EdgePredicate pass = [](std::uint32_t, const Edge& e) { return e.to != 3; };
    const EdgeCost winter = [](std::uint32_t, const Edge& e) { return static_cast<std::int64_t>(e.cost) * 2; };
    const ShortestPath p = dijkstra(g, 0, pass, winter);
    SIM_CHECK_EQ(p.dist[4], 4LL);  // 0-1-4: (1 + 1) * 2
    SIM_CHECK_EQ(p.parent[4], 1U);
    const ShortestPath to_target = dijkstra(g, 0, pass, winter, 1);
    SIM_CHECK_EQ(to_target.dist[1], 2LL);
    SIM_CHECK_EQ(to_target.settled_order.size(), 2U);
}

SIM_TEST(dijkstra_unreachable_and_blocked) {
    Graph g(3);
    g.add_edge(0, 1, 5, 0);
    g.finalize();
    const ShortestPath p = dijkstra(g, 0, nullptr, nullptr);
    SIM_CHECK_EQ(p.dist[1], 5LL);
    SIM_CHECK_EQ(p.dist[2], kInfDist);
    SIM_CHECK_EQ(p.parent[1], 0U);
    SIM_CHECK_EQ(p.parent[2], kNoNode);
}

SIM_TEST(bfs_bounded_by_edges) {
    Graph g(6);
    g.add_edge(0, 1, 1, 0);
    g.add_edge(1, 2, 1, 0);
    g.add_edge(2, 3, 1, 0);
    g.add_edge(0, 4, 1, 0);
    g.add_edge(4, 5, 1, 0);
    g.finalize();
    const auto d2 = bfs_depths(g, 0, 2, nullptr);
    SIM_CHECK_EQ(d2[1], 1);
    SIM_CHECK_EQ(d2[2], 2);
    SIM_CHECK_EQ(d2[3], -1);
    SIM_CHECK_EQ(d2[4], 1);
    SIM_CHECK_EQ(d2[5], 2);
    // Blocking edge 1->2 makes node 2 unreachable.
    const EdgePredicate pass = [](std::uint32_t, const Edge& e) { return e.to != 2; };
    const auto d3 = bfs_depths(g, 0, 3, pass);
    SIM_CHECK_EQ(d3[2], -1);
    SIM_CHECK_EQ(d3[3], -1);
    SIM_CHECK_EQ(bfs_depths(g, 0, 0, nullptr)[0], 0);
}

SIM_TEST(graph_finalize_sorts_adjacency) {
    Graph g(3);
    g.add_edge(0, 2, 5, 0);
    g.add_edge(0, 1, 3, 0);
    g.finalize();
    SIM_CHECK_EQ(g.edges_from(0)[0].to, 1U);
    SIM_CHECK_EQ(g.edges_from(0)[1].to, 2U);
}

SIM_TEST_MAIN("sim_graph")
