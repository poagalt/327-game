#ifndef PATHFINDING_H
#define PATHFINDING_H
#include "MapComponents.hpp"

int** tunnelingDistanceMap(const Dungeon&);
int** nonTunnelingDistanceMap(const Dungeon&);
int nonTunnelingLocValid(int row, int col, const Dungeon& d);
// Frees a ROWS-tall distance map (no-op on NULL). Centralizes the free pattern
// repeated in runGame, the generators, and freeMemory.
void freeDistMap(int** map);

#endif