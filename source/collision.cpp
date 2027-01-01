// Height-field collision for the flight: the land model's triangles (ground,
// volcano, buildings, islands) are rasterised into a square grid, and the
// flight clamps its world Y to World_FlightFloor so the Pokemon cannot pass
// through anything.  Pure C++ with no 3DS dependencies, so the host tests
// drive the exact same code as the console build.
#include "game.h"
#include <cmath>

// World size of one grid cell: 2 * (192 * LAND_SCALE) / (192 * LAND_SCALE) =
// 2 world units on each side.  The grid grows with the land (576 x 576 cells
// covering +-576 at LAND_SCALE 3), so collision keeps the v1.4 precision.
static const float kCellSize = (2.0f * WORLD_HALF_EXTENT) / (float)WORLD_GRID;

// Highest triangle top per cell, 0 = nothing there (water / outside the map).
static float s_worldHeight[WORLD_GRID * WORLD_GRID];

// Empties the height field (every cell 0).  Called before a model's triangles
// are added, and by the host tests before building a synthetic obstacle.
void World_ClearCollision(void) {
    for (int i = 0; i < WORLD_GRID * WORLD_GRID; ++i) s_worldHeight[i] = 0.0f;
}

// Grid index for a world coordinate, clamped to the grid (callers check
// whether the coordinate is inside the covered area first where it matters).
static int cellCoord(float v) {
    int i = (int)floorf((v + WORLD_HALF_EXTENT) / kCellSize);
    if (i < 0) i = 0;
    if (i >= WORLD_GRID) i = WORLD_GRID - 1;
    return i;
}

// Rasterises one land triangle into the height field: its top (the highest of
// the three vertex Y values) is stored in every cell overlapped by its XZ
// bounding box, keeping the larger value.  This is deliberately conservative
// (the whole box, not the exact triangle footprint), so a building corner
// cannot poke between cells.  Triangles at or below sea level (top <= 0) are
// skipped because FLIGHT_MIN_Y already clears them, and a triangle with any
// NaN coordinate is ignored by the negated range comparisons below.
void World_AddCollisionTriangle(float x0, float y0, float z0,
                                float x1, float y1, float z1,
                                float x2, float y2, float z2) {
    float h = y0;
    if (y1 > h) h = y1;
    if (y2 > h) h = y2;
    // Triangles at or below sea level are covered by FLIGHT_MIN_Y already.
    if (!(h > 0.0f)) return;

    float minX = x0 < x1 ? x0 : x1; if (x2 < minX) minX = x2;
    float maxX = x0 > x1 ? x0 : x1; if (x2 > maxX) maxX = x2;
    float minZ = z0 < z1 ? z0 : z1; if (z2 < minZ) minZ = z2;
    float maxZ = z0 > z1 ? z0 : z1; if (z2 > maxZ) maxZ = z2;
    // Written as negated comparisons so a NaN triangle is ignored too.
    if (!(maxX >= -WORLD_HALF_EXTENT) || !(minX <= WORLD_HALF_EXTENT) ||
        !(maxZ >= -WORLD_HALF_EXTENT) || !(minZ <= WORLD_HALF_EXTENT)) return;

    int ix0 = cellCoord(minX), ix1 = cellCoord(maxX);
    int iz0 = cellCoord(minZ), iz1 = cellCoord(maxZ);
    for (int iz = iz0; iz <= iz1; ++iz) {
        for (int ix = ix0; ix <= ix1; ++ix) {
            float& cell = s_worldHeight[iz * WORLD_GRID + ix];
            if (h > cell) cell = h;
        }
    }
}

// Tallest cell in the 3x3 neighbourhood of the cell containing (x, z).  The
// wider neighbourhood keeps the flight from clipping a building corner or a
// ridge that lies between cell centres.  Returns 0 over water and for points
// outside the +-WORLD_HALF_EXTENT square (checked with negated comparisons so
// NaN also yields 0).
float World_TerrainHeight(float x, float z) {
    if (!(x >= -WORLD_HALF_EXTENT && x < WORLD_HALF_EXTENT &&
          z >= -WORLD_HALF_EXTENT && z < WORLD_HALF_EXTENT)) return 0.0f;
    int ix = cellCoord(x), iz = cellCoord(z);
    float best = 0.0f;
    for (int dz = -1; dz <= 1; ++dz) {
        int jz = iz + dz;
        if (jz < 0 || jz >= WORLD_GRID) continue;
        for (int dx = -1; dx <= 1; ++dx) {
            int jx = ix + dx;
            if (jx < 0 || jx >= WORLD_GRID) continue;
            float h = s_worldHeight[jz * WORLD_GRID + jx];
            if (h > best) best = h;
        }
    }
    return best;
}

// Lowest world Y the flight may occupy at (x, z): FLIGHT_CLEARANCE above the
// terrain height there, but never below FLIGHT_MIN_Y (so water and flat land
// give FLIGHT_MIN_Y).  The flight logic and the loop path both clamp to it.
float World_FlightFloor(float x, float z) {
    float floorY = World_TerrainHeight(x, z) + FLIGHT_CLEARANCE;
    if (floorY < FLIGHT_MIN_Y) floorY = FLIGHT_MIN_Y;
    return floorY;
}
