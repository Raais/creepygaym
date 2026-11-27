#pragma once

struct ImportedMountain {
    float x, z, width, depth, floor, rise;
    int grid;
};
inline constexpr ImportedMountain importedMassif{-725, -1940, 1800, 1330, -55, 785, 161};
inline constexpr ImportedMountain importedRidge{-495, -660, 540, 470, -24, 175, 81};
