#include <stdlib.h>
#include <stdio.h>
#include <limits.h>
#include <queue>
#include <vector>
#include <utility>
#include <functional>
#include "PathFinding.hpp"
#include "GeneralUtil.hpp"
#include "Entities.hpp"
#include "GameConstants.hpp"

int dirs[8][2] = {{1, 0}, {0, 1}, {1, 1}, {-1, 0}, {0, -1}, {-1, -1}, {1, -1}, {-1, 1}};

int nonTunnelingLocValid(int row, int col, const Dungeon& d) {
    if(row >= 1 && row <= MAX_USE_ROW && col >= 1 && col <= MAX_USE_COL) {
        char t = d.map[row][col].type;
        if(t == '.' || t == '>' || t == '<' || t == '#' || t == GOLD_PILE_TYPE) {
            return 1;
        }
    }
    return 0;
}

void freeDistMap(int** map) {
    if(!map) return;
    for(int i = 0; i < ROWS; i++) free(map[i]);
    free(map);
}

// Dijkstra flood fill from the player. The only difference between the tunneling and
// non-tunneling maps is which neighbours are reachable and what a step costs, so both
// share this body.
//
// b705 (owner round-59 #4, the run-efficiency pass): this used to pop traverse[0] and
// backfill it with the last entry -- an UNORDERED bag, not a heap. That is still correct
// (a cell is only ever re-pushed when its cost strictly improves, so the fill converges on
// the true shortest paths either way) but it is not Dijkstra, and with the tunneling map's
// non-uniform weights it degenerated badly: every cheaper route into a cell re-pushed that
// cell AND cascaded into all eight of its neighbours again. Measured over five seeds at
// depth 9, one tunneling map cost 451k-744k relaxations on a 4500-cell grid -- about 165
// pushes per cell where Dijkstra needs at most eight -- and 39.2 ms of a -O0 build's time.
// It ran TWICE PER PLAYER MOVE (refreshDistanceMaps), which is where the game's per-move
// hitch came from; the non-tunneling map, whose weights are all 1, converged immediately at
// 0.19 ms and hid the problem.
//
// A real priority queue with lazy deletion pops each cell at its final cost exactly once, so
// the relaxation count drops to the edge count. The RESULT IS UNCHANGED -- both versions
// compute true shortest paths; this one just stops doing the same work 20 times over.
static int** computeDistanceMap(const Dungeon& d, bool tunneling) {
    int **costs = (int**) mallocPlus(ROWS * sizeof(int*));
    for (int i = 0; i < ROWS; i++) {
        costs[i] = (int*) mallocPlus(COLS * sizeof(int));
    }
    for(int i = 0; i < ROWS; i++) { // initialize everything as unreachable for now
        for(int j = 0; j < COLS; j++) {
            costs[i][j] = INT_MAX;
        }
    }
    costs[d.player->row][d.player->col] = 0;

    // (cost, row, col), smallest cost first. greater<> makes the max-heap a min-heap.
    typedef std::pair<int, std::pair<int, int> > QNode;
    std::priority_queue<QNode, std::vector<QNode>, std::greater<QNode> > pq;
    pq.push(std::make_pair(0, std::make_pair(d.player->row, d.player->col)));

    while(!pq.empty()) {
        QNode cur = pq.top(); pq.pop();
        int ccost = cur.first, crow = cur.second.first, ccol = cur.second.second;
        if(ccost > costs[crow][ccol]) { continue; } // lazy deletion: a stale copy of this cell
        for(int i = 0; i < 8; i++) {
            int row = crow + dirs[i][0];
            int col = ccol + dirs[i][1];
            bool reachable = tunneling
                ? (row >= 1 && row <= MAX_USE_ROW && col >= 1 && col <= MAX_USE_COL)
                : nonTunnelingLocValid(row, col, d);
            if(reachable) {
                // tunneling pays for chipping through rock; floors (hardness 0) cost 1
                int weight = tunneling ? 1 + (d.map[row][col].hardness / DIG_RATE) : 1;
                int cost = ccost + weight;
                if(cost < costs[row][col]) {
                    costs[row][col] = cost;
                    pq.push(std::make_pair(cost, std::make_pair(row, col)));
                }
            }
        }
    }
    costs[d.player->row][d.player->col] = 0;
    return costs;
}

int** tunnelingDistanceMap(const Dungeon& d) {
    return computeDistanceMap(d, true);
}

int** nonTunnelingDistanceMap(const Dungeon& d) {
    return computeDistanceMap(d, false);
}