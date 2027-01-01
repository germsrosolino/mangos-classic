#include "Diagnostics/RealmMemoryLedger.h"
#include <cassert>
#include <thread>
#include <vector>

int main()
{
    RealmMemory::TileLedger ledger;
    auto check = [&](uint64_t tiles, uint64_t bytes, uint64_t orphan, uint64_t orphanBytes, uint64_t grids) {
        const auto s = ledger.Snapshot();
        assert(s.tiles == tiles && s.bytes == bytes);
        assert(s.noTerrainTiles == orphan && s.noTerrainBytes == orphanBytes);
        assert(s.terrainGrids == grids);
    };
    check(0, 0, 0, 0, 0);
    ledger.SetTile(0, 32, 32, 100);
    check(1, 100, 1, 100, 0);
    ledger.SetTerrain(0, 32, 32, true);
    check(1, 100, 0, 0, 1);
    ledger.SetTerrain(1, 32, 32, true);
    ledger.SetTile(1, 32, 32, 200);
    check(2, 300, 0, 0, 2);
    ledger.SetTerrain(0, 32, 32, false);
    check(2, 300, 1, 100, 1);
    ledger.SetTile(0, 32, 32, 0);
    ledger.SetTile(0, 32, 32, 0);
    check(1, 200, 0, 0, 1);
    ledger.SetTile(1, 32, 32, 250);
    check(1, 250, 0, 0, 1);
    ledger.SetTile(1, 32, 32, 0);
    ledger.SetTerrain(1, 32, 32, false);
    check(0, 0, 0, 0, 0);

    std::vector<std::thread> threads;
    for (uint32_t map = 0; map < 8; ++map)
        threads.emplace_back([&, map] {
            for (uint32_t x = 0; x < 64; ++x)
            {
                ledger.SetTile(map, x, 0, 123);
                ledger.SetTerrain(map, x, 0, true);
                RealmMemory::Count(RealmMemory::CreatureGeneric, 1);
            }
            for (uint32_t x = 0; x < 32; ++x)
                ledger.SetTerrain(map, x, 0, false);
        });
    for (auto& thread : threads)
        thread.join();
    check(512, 512 * 123, 256, 256 * 123, 256);
    assert(RealmMemory::CountOf(RealmMemory::CreatureGeneric) == 512);
    RealmMemory::Count(RealmMemory::CreatureGeneric, -512);
    assert(RealmMemory::CountOf(RealmMemory::CreatureGeneric) == 0);
    assert(RealmMemory::CountOf(RealmMemory::CreaturePet) == 0);
    ledger.ClearTiles();
    check(0, 0, 0, 0, 256);
}
