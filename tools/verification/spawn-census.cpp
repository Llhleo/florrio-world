// Optional offline census. Link the SAME harness against two world_core builds:
// see docs/protocol/high-rarity-ecology.md for the reproducible command.
#include "world/world_instance.hpp"

#include <iostream>
#include <memory>
#include <vector>

namespace w = florr::world;
struct Counts { std::size_t heads{}, mythic{}, ultra{}, super{}, capacity{}; };

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: spawn-census <source-root>\n";
    return 1;
  }
  const std::string root = argv[1];
  const auto catalog = std::make_shared<const w::WorldCatalog>(
      w::WorldCatalog::load(root + "/data/catalog/catalog.json"));
  std::cout << "map,zone,difficulty,slots,seeds,heads,mythic,ultra,super\n";
  for (const std::string key : {"garden", "desert", "ocean", "jungle", "sewers", "ant_hell",
                                "factory", "hel", "training_grounds"}) {
    const auto map = std::make_shared<const w::GardenMap>(
        w::GardenMap::load(root + "/data/maps/world/" + key + ".compiled.json"));
    const auto& areas = map->spawn_areas();
    std::vector<Counts> counts(areas.size());
    for (unsigned seed = 1; seed <= 24; ++seed) {
      w::WorldInstance world(florr::core::WorldInstanceId(1), map, seed, catalog);
      world.set_ecology_budget(1536);
      world.step(0.05);
      const auto status = world.spawn_area_status();
      for (std::size_t i = 0; i < status.size(); ++i) counts[i].capacity = status[i].capacity;
      for (const auto& e : world.visible_entities()) {
        const auto* p = world.profile(e.id);
        if (!p->spawn_area || p->segment || p->owner.valid() ||
            p->map_object != w::MapObjectKind::none) continue;
        auto& c = counts[*p->spawn_area];
        ++c.heads;
        c.mythic += e.rarity == w::Rarity::mythic;
        c.ultra += e.rarity == w::Rarity::ultra;
        c.super += e.rarity == w::Rarity::super;
      }
    }
    for (std::size_t i = 0; i < areas.size(); ++i) {
      const auto& a = areas[i];
      const auto& c = counts[i];
      if (a.force_rarity || a.point_spawn || a.density == 0) continue;
      std::cout << key << ',' << a.id << ',' << a.difficulty << ',' << c.capacity
                << ",24," << c.heads << ',' << c.mythic << ',' << c.ultra << ',' << c.super << '\n';
    }
  }
}
