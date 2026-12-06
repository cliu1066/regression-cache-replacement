// A* grid pathfinding workload (stand-in for SPEC 473.astar).
//
// Uses the unmodified header-only library from
// https://github.com/justinhj/astar-algorithm-cpp (third_party/astar, MIT):
// a binary-heap open list (std::vector), an std::unordered_set closed/node
// map and a fixed-size node pool. The search loop and MapSearchNode below
// follow the library's own mazebench.cpp; the only change is that the maze
// is generated in memory (no file I/O on the target) and that the output is
// a checksum instead of timing.
//
// The core has no FPU and the toolchain has no soft-float libraries, so no
// F/D instruction may execute. Two compile-time substitutions, no edits to
// the library source:
//   - `float` is macro-replaced by `int` while the library is included.
//     Every cost here is a small integer, which float represents exactly,
//     so the searches and solutions are those of the float build;
//   - std::unordered_set (whose float load factor executes F instructions
//     on construction) is replaced by wl_hash_set.h, a plain chained hash
//     set with the same interface. Its iteration order differs, so node
//     free/reuse order in the library's pool differs from a native build.
//
// Sizing: ASTAR_W x ASTAR_H grid (int per cell), ASTAR_SEARCHES searches
// between random open cells, ASTAR_WALL_PCT percent walls.

#include "bench.h"

#include <stdlib.h>

// Pull in every standard header first so the macro below only touches the
// library itself.
#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <unordered_set>
#include <vector>
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "wl_hash_set.h"

// The library names std::unordered_set; point that name at wl_hash_set.
namespace std {
template <class T, class Hash, class Eq>
using wl_unordered_set = ::wl_hash_set<T, Hash, Eq>;
}

#define float int
#define unordered_set wl_unordered_set
#include "stlastar.h"
#undef unordered_set
#undef float

#ifndef ASTAR_W
#define ASTAR_W 64
#endif
#ifndef ASTAR_H
#define ASTAR_H 64
#endif
#ifndef ASTAR_SEARCHES
#define ASTAR_SEARCHES 4
#endif
#ifndef ASTAR_WALL_PCT
#define ASTAR_WALL_PCT 25
#endif

static const int g_grid_width = ASTAR_W;
static const int g_grid_height = ASTAR_H;
static int *world_map;

static int GetMap(int x, int y)
{
    if (x < 0 || x >= g_grid_width || y < 0 || y >= g_grid_height)
        return 9;
    return world_map[(y * g_grid_width) + x];
}

// ---- MapSearchNode: as in upstream mazebench.cpp -------------------------

class MapSearchNode {
   public:
    int x;
    int y;

    MapSearchNode() : x(0), y(0) {}
    MapSearchNode(int px, int py) : x(px), y(py) {}

    int GoalDistanceEstimate(MapSearchNode& nodeGoal) {
        return abs(x - nodeGoal.x) + abs(y - nodeGoal.y);
    }
    bool IsGoal(MapSearchNode& nodeGoal) {
        return (x == nodeGoal.x) && (y == nodeGoal.y);
    }
    bool GetSuccessors(AStarSearch<MapSearchNode>* astarsearch, MapSearchNode* parent_node);
    int GetCost(MapSearchNode& /*successor*/) {
        return GetMap(x, y);
    }
    bool IsSameState(MapSearchNode& rhs) {
        return (x == rhs.x) && (y == rhs.y);
    }
    size_t Hash() {
        size_t h1 = std::hash<int>{}(x);
        size_t h2 = std::hash<int>{}(y);
        return h1 ^ (h2 << 1);
    }
};

bool MapSearchNode::GetSuccessors(AStarSearch<MapSearchNode>* astarsearch,
                                  MapSearchNode* parent_node)
{
    int parent_x = -1;
    int parent_y = -1;

    if (parent_node) {
        parent_x = parent_node->x;
        parent_y = parent_node->y;
    }

    MapSearchNode NewNode;

    if ((GetMap(x - 1, y) < 9) && !((parent_x == x - 1) && (parent_y == y))) {
        NewNode = MapSearchNode(x - 1, y);
        astarsearch->AddSuccessor(NewNode);
    }
    if ((GetMap(x, y - 1) < 9) && !((parent_x == x) && (parent_y == y - 1))) {
        NewNode = MapSearchNode(x, y - 1);
        astarsearch->AddSuccessor(NewNode);
    }
    if ((GetMap(x + 1, y) < 9) && !((parent_x == x + 1) && (parent_y == y))) {
        NewNode = MapSearchNode(x + 1, y);
        astarsearch->AddSuccessor(NewNode);
    }
    // (sic) upstream compares against (x + 1, y + 1) here; kept as is.
    if ((GetMap(x, y + 1) < 9) && !((parent_x == x + 1) && (parent_y == y + 1))) {
        NewNode = MapSearchNode(x, y + 1);
        astarsearch->AddSuccessor(NewNode);
    }
    return true;
}

// ---- map generation (setup) ---------------------------------------------

static void make_map(wl_rng* r)
{
    world_map = static_cast<int*>(wl_malloc(sizeof(int) * g_grid_width * g_grid_height));
    for (int i = 0; i < g_grid_width * g_grid_height; i++) {
        // walls (9) plus open terrain with costs 1..4, as in findpath.cpp
        world_map[i] = (int)wl_rng_below(r, 100) < ASTAR_WALL_PCT
                           ? 9
                           : 1 + (int)wl_rng_below(r, 4);
    }
}

static MapSearchNode random_open_cell(wl_rng* r)
{
    MapSearchNode n;

    do {
        n.x = (int)wl_rng_below(r, g_grid_width);
        n.y = (int)wl_rng_below(r, g_grid_height);
    } while (GetMap(n.x, n.y) >= 9);
    return n;
}

int main()
{
    wl_rng rng;
    MapSearchNode starts[ASTAR_SEARCHES], goals[ASTAR_SEARCHES];
    uint64_t ck = 0;
    unsigned successes = 0, failures = 0;

    wl_start("astar");
    wl_rng_seed(&rng, 12345);
    make_map(&rng);
    for (int i = 0; i < ASTAR_SEARCHES; i++) {
        starts[i] = random_open_cell(&rng);
        goals[i] = random_open_cell(&rng);
    }
    printf("grid %dx%d, %d searches\n", g_grid_width, g_grid_height, ASTAR_SEARCHES);

    AStarSearch<MapSearchNode>* astarsearch =
        new AStarSearch<MapSearchNode>((g_grid_width * g_grid_height) + 1);

    {
        BENCH_BEGIN();
        for (int i = 0; i < ASTAR_SEARCHES; ++i) {
            astarsearch->SetStartAndGoalStates(starts[i], goals[i]);

            unsigned int SearchState;
            do {
                SearchState = astarsearch->SearchStep();
            } while (SearchState == AStarSearch<MapSearchNode>::SEARCH_STATE_SEARCHING);

            if (SearchState == AStarSearch<MapSearchNode>::SEARCH_STATE_SUCCEEDED) {
                successes++;
                // Fold the path into the checksum (walks the solution list).
                int len = 0;
                for (MapSearchNode* n = astarsearch->GetSolutionStart(); n;
                     n = astarsearch->GetSolutionNext()) {
                    ck = wl_hash(ck, (uint64_t)(n->x * g_grid_height + n->y));
                    len++;
                }
                ck = wl_hash(ck, (uint64_t)len);
                astarsearch->FreeSolutionNodes();
            } else {
                failures++;
            }
            ck = wl_hash(ck, (uint64_t)astarsearch->GetStepCount());
            astarsearch->EnsureMemoryFreed();
        }
        BENCH_END("astar");
    }

    printf("succeeded %u, failed %u\n", successes, failures);
    ck = wl_hash(ck, successes);
    wl_checksum(ck);
    return 0;
}
