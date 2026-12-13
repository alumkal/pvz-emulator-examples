#pragma once

#include <map>

#include "seml/types.h"

struct Test {
    std::vector<Op> ops;
    std::vector<std::vector<unique_plant>> plants_to_be_shoveled;
    std::vector<pvz_emulator::object::plant*> protect_plants;
    std::map<pvz_emulator::object::zombie_type, int> spawn_counts; // zombies kept after the row filter
};
