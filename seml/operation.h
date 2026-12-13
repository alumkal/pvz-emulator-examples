#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>

#include "constants/constants.h"
#include "reader/types.h"
#include "types.h"
#include "world.h"

pvz_emulator::object::plant& plant_fodder(
    pvz_emulator::world& w, const Fodder& fodder, const CardPos& pos)
{
    auto plant_type = pvz_emulator::object::plant_type::umbrella_leaf;
    if (fodder == Fodder::Puff) {
        plant_type = pvz_emulator::object::plant_type::sunshroom;
    } else if (fodder == Fodder::Pot) {
        plant_type = pvz_emulator::object::plant_type::flower_pot;
    }
    return w.plant_factory.create(plant_type, pos.row - 1, pos.col - 1);
}

std::vector<size_t> choose_by_giga_pos(pvz_emulator::world& w,
    const std::vector<CardPos>& positions, int choose, const std::unordered_set<int>& waves)
{
    const int GIGA_X_MAX = 1000;
    std::array<int, 6> giga_min_x;
    std::fill(giga_min_x.begin(), giga_min_x.end(), GIGA_X_MAX);
    for (const auto& z : w.scene.zombies) {
        if (!z.is_dead && z.is_not_dying
            && z.type == pvz_emulator::object::zombie_type::giga_gargantuar
            && (waves.empty() || waves.count(z.spawn_wave)) && (z.int_x < giga_min_x[z.row])) {
            giga_min_x[z.row] = z.int_x;
        }
    }

    std::unordered_set<size_t> indices;
    indices.reserve(positions.size());
    for (size_t i = 0; i < positions.size(); i++) {
        indices.insert(i);
    }

    std::vector<size_t> res;
    res.reserve(choose);
    for (int i = 0; i < choose; i++) {
        int min_x = GIGA_X_MAX;
        std::optional<size_t> best_index;
        for (const auto& index : indices) {
            if (giga_min_x[positions[index].row - 1] < min_x) {
                min_x = giga_min_x[positions[index].row - 1];
                best_index = index;
            }
        }
        if (!best_index.has_value()) {
            break;
        } else {
            indices.erase(*best_index);
            res.push_back(*best_index);
        }
    }
    return res;
}

std::vector<size_t> choose_by_num(pvz_emulator::world& w,
    const std::vector<CardPos>& card_positions, int choose, const std::unordered_set<int>& waves,
    const std::unordered_set<pvz_emulator::object::zombie_type>& target_zombies,
    int max_card_zombie_row_diff)
{
    std::array<int, 6> target_zombie_count = {};
    for (const auto& z : w.scene.zombies) {
        if (!z.is_dead && z.is_not_dying && target_zombies.count(z.type)
            && (waves.empty() || waves.count(z.spawn_wave))) {
            target_zombie_count[z.row]++;
        }
    }

    std::unordered_set<size_t> indices;
    indices.reserve(card_positions.size());
    for (size_t i = 0; i < card_positions.size(); i++) {
        indices.insert(i);
    }

    std::vector<size_t> res;
    res.reserve(choose);
    for (int i = 0; i < choose; i++) {
        int max_target_zombie_sum = -1;
        std::optional<size_t> best_index;

        for (const auto& index : indices) {
            auto card_row = card_positions[index].row - 1;
            int target_zombie_sum = 0;
            for (int zombie_row = card_row - max_card_zombie_row_diff;
                zombie_row <= card_row + max_card_zombie_row_diff; zombie_row++) {
                if (zombie_row >= 0 && zombie_row < 6) {
                    target_zombie_sum += target_zombie_count[zombie_row];
                }
            }

            if (target_zombie_sum > max_target_zombie_sum) {
                max_target_zombie_sum = target_zombie_sum;
                best_index = index;
            }
        }
        if (!best_index.has_value()) {
            break;
        } else {
            res.push_back(*best_index);
            indices.erase(*best_index);
        }
    }
    return res;
}

namespace _fodder_internal {

// A tile filled by one fodder action. `fodders[0]` is planted first; the rest are its
// own backups (repeated rows of a plain C), used in order.
struct FodderSlot {
    CardPos pos;
    std::vector<Fodder> fodders;
    size_t next = 0;
    unique_plant plant = {nullptr, 0};
};

struct FodderGroup {
    std::vector<FodderSlot> slots;
    // Backups shared by every slot (C_POS / C_NUM with choose above the row count).
    std::vector<Fodder> pool;
    size_t next_pool = 0;
};

using FodderPlants = std::function<std::vector<unique_plant>&()>;

struct FodderState {
    FodderGroup group;
    FodderPlants plants;
};

// A smashed plant lingers on the tile for a while, but it no longer works as a fodder.
bool is_fodder_gone(const unique_plant& p)
{
    return !p.is_valid() || p.ptr->is_dead || p.ptr->is_smashed;
}

void plant_into_slot(
    pvz_emulator::world& w, FodderState& state, FodderSlot& slot, const Fodder& fodder)
{
    auto& p = plant_fodder(w, fodder, slot.pos);
    slot.plant = {&p, p.uuid};
    state.plants().push_back(slot.plant);
}

// Plants the group at `tick`. Until `shovel_tick`, a fodder that died or got smashed is
// replaced by a backup at the end of that frame (if `has_backups`). At `shovel_tick` every
// fodder of the group still alive is shoveled; `shovel_tick == -1` keeps them.
// `plan` picks the slots when the group is planted; every planted fodder is appended to
// `plants()`.
void insert_fodder_group(std::vector<Op>& ops, int tick, int shovel_tick, bool has_backups,
    std::function<FodderGroup(pvz_emulator::world&)> plan, FodderPlants plants)
{
    auto state = std::make_shared<FodderState>();
    state->plants = std::move(plants);

    ops.push_back({tick, [state, plan](pvz_emulator::world& w) {
                       state->group = plan(w);
                       for (auto& slot : state->group.slots) {
                           plant_into_slot(w, *state, slot, slot.fodders[slot.next++]);
                       }
                   }});

    if (shovel_tick == -1) {
        return;
    }

    if (has_backups) {
        auto replant = [state](pvz_emulator::world& w) {
            auto& group = state->group;
            for (auto& slot : group.slots) {
                if (!is_fodder_gone(slot.plant)) {
                    continue;
                }
                if (slot.next < slot.fodders.size()) {
                    plant_into_slot(w, *state, slot, slot.fodders[slot.next++]);
                } else if (group.next_pool < group.pool.size()) {
                    plant_into_slot(w, *state, slot, group.pool[group.next_pool++]);
                }
            }
        };
        for (int t = tick + 1; t < shovel_tick; t++) {
            ops.push_back({t, replant});
        }
    }

    ops.push_back({shovel_tick, [state](pvz_emulator::world& w) {
                       for (const auto& plant : state->plants()) {
                           if (plant.is_valid()) {
                               w.plant_factory.destroy(*plant.ptr);
                           }
                       }
                   }});
}

int get_fodder_shovel_tick(int tick, int time, int shovel_time)
{
    return shovel_time == -1 ? -1 : tick - time + shovel_time;
}

} // namespace _fodder_internal

// Plain C: a row written several times gets one fodder planted and the others as backups.
void insert_fodder(std::vector<Op>& ops, int tick, const FixedFodder* fodder,
    _fodder_internal::FodderPlants plants)
{
    using namespace _fodder_internal;
    assert(fodder->fodders.size() == fodder->positions.size());

    FodderGroup group;
    bool has_backups = false;
    for (size_t i = 0; i < fodder->positions.size(); i++) {
        const auto& pos = fodder->positions[i];
        auto it = std::find_if(group.slots.begin(), group.slots.end(),
            [&pos](const FodderSlot& slot) { return slot.pos.row == pos.row; });
        if (it == group.slots.end()) {
            group.slots.push_back({pos, {fodder->fodders[i]}});
        } else {
            it->fodders.push_back(fodder->fodders[i]);
            has_backups = true;
        }
    }

    insert_fodder_group(ops, tick,
        get_fodder_shovel_tick(tick, fodder->time, fodder->shovel_time), has_backups,
        [group](pvz_emulator::world&) { return group; }, std::move(plants));
}

// C_POS / C_NUM: `choose` fodders in total. Up to one per row is planted on the rows picked
// at plant time; the rest replace whichever of those fodders is gone first. Fodder types
// follow the written order (the first picked row gets the first one), then Normal.
void insert_fodder(std::vector<Op>& ops, int tick, const SmartFodder* fodder,
    _fodder_internal::FodderPlants plants)
{
    using namespace _fodder_internal;
    using zombie_type = pvz_emulator::object::zombie_type;

    auto symbol = fodder->symbol;
    auto fodders = fodder->fodders;
    auto positions = fodder->positions;
    auto choose = static_cast<size_t>(fodder->choose);
    auto waves = fodder->waves;
    auto initial = std::min(choose, positions.size());

    auto plan = [symbol, fodders, positions, choose, waves, initial](pvz_emulator::world& w) {
        std::vector<size_t> chosen;
        if (symbol == "C") {
            for (size_t i = 0; i < initial; i++) {
                chosen.push_back(i);
            }
        } else if (symbol == "C_POS") {
            chosen = choose_by_giga_pos(w, positions, static_cast<int>(initial), waves);
        } else if (symbol == "C_NUM") {
            chosen = choose_by_num(w, positions, static_cast<int>(initial), waves,
                {zombie_type::ladder, zombie_type::jack_in_the_box}, 0);
        } else {
            assert(false && "unreachable");
        }

        auto fodder_at = [&fodders](size_t k) {
            return k < fodders.size() ? fodders[k] : Fodder::Normal;
        };

        FodderGroup group;
        for (size_t k = 0; k < chosen.size(); k++) {
            group.slots.push_back({positions[chosen[k]], {fodder_at(k)}});
        }
        for (size_t k = 0; k < choose - initial; k++) {
            group.pool.push_back(fodder_at(chosen.size() + k));
        }
        return group;
    };

    insert_fodder_group(ops, tick,
        get_fodder_shovel_tick(tick, fodder->time, fodder->shovel_time), choose > initial, plan,
        std::move(plants));
}

int get_fixed_card_op_tick(const FixedCard* fixed_card, int tick)
{
    auto plant_type = fixed_card->plant_type;

    if (plant_type == pvz_emulator::object::plant_type::jalapeno
        || plant_type == pvz_emulator::object::plant_type::cherry_bomb
        || plant_type == pvz_emulator::object::plant_type::doomshroom) {
        return tick - 99;
    } else if (plant_type == pvz_emulator::object::plant_type::squash) {
        return tick - 181;
    } else if (plant_type == pvz_emulator::object::plant_type::garlic) {
        return tick;
    } else {
        assert(false && "unreachable");
        return 0;
    }
}

int get_smart_card_op_tick(const SmartCard* smart_card, int tick)
{
    auto plant_type = smart_card->plant_type;

    if (plant_type == pvz_emulator::object::plant_type::jalapeno
        || plant_type == pvz_emulator::object::plant_type::cherry_bomb) {
        return tick - 99;
    } else if (plant_type == pvz_emulator::object::plant_type::squash) {
        return tick - 181;
    } else {
        assert(false && "unreachable");
        return 0;
    }
}

int get_smart_card_max_card_zombie_row_diff(const SmartCard* smart_card)
{
    auto plant_type = smart_card->plant_type;

    if (plant_type == pvz_emulator::object::plant_type::cherry_bomb) {
        return 1;
    } else if (plant_type == pvz_emulator::object::plant_type::jalapeno
        || plant_type == pvz_emulator::object::plant_type::squash) {
        return 0;
    } else {
        assert(false && "unreachable");
        return 0;
    }
}

int get_cob_fly_time(
    const pvz_emulator::object::scene_type& scene_type, int row, double col, int cob_col = -1)
{
    if (is_backyard(scene_type) && (row == 3 || row == 4)) {
        return 378;
    } else if (is_roof(scene_type)) {
        assert(cob_col != -1);
        return get_roof_cob_fly_time(col, cob_col);
    } else {
        return 373;
    }
}
