/*
 * World of Jeremy: read-only memory residency diagnostics.
 * No eviction or ownership decisions are made by this class.
 */
#ifndef REALM_MEMORY_LEDGER_H
#define REALM_MEMORY_LEDGER_H

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <tuple>

namespace RealmMemory
{
    enum ObjectKind { CreatureGeneric, CreaturePet, CreatureTotem, CreatureTempSummon,
                      GameObject, GridMap, ObjectKindCount };

    struct TileSnapshot
    {
        uint64_t tiles = 0;
        uint64_t bytes = 0;
        uint64_t noTerrainTiles = 0;
        uint64_t noTerrainBytes = 0;
        uint64_t terrainGrids = 0;
    };

    class TileLedger
    {
        using Key = std::tuple<uint32_t, uint32_t, uint32_t>;
        struct Entry
        {
            uint64_t bytes = 0;
            bool terrain = false;
        };

        std::mutex mutex;
        std::map<Key, Entry> entries;

    public:
        void SetTile(uint32_t map, uint32_t x, uint32_t y, uint64_t bytes)
        {
            std::lock_guard<std::mutex> lock(mutex);
            const Key key{map, x, y};
            if (bytes)
                entries[key].bytes = bytes;
            else if (auto it = entries.find(key); it != entries.end())
            {
                it->second.bytes = 0;
                if (!it->second.terrain)
                    entries.erase(it);
            }
        }

        void SetTerrain(uint32_t map, uint32_t x, uint32_t y, bool present)
        {
            std::lock_guard<std::mutex> lock(mutex);
            const Key key{map, x, y};
            if (present)
                entries[key].terrain = true;
            else if (auto it = entries.find(key); it != entries.end())
            {
                it->second.terrain = false;
                if (!it->second.bytes)
                    entries.erase(it);
            }
        }

        void ClearTiles()
        {
            std::lock_guard<std::mutex> lock(mutex);
            for (auto it = entries.begin(); it != entries.end();)
            {
                if (it->second.terrain)
                {
                    it->second.bytes = 0;
                    ++it;
                }
                else
                    it = entries.erase(it);
            }
        }

        TileSnapshot Snapshot()
        {
            std::lock_guard<std::mutex> lock(mutex);
            TileSnapshot result;
            for (const auto& item : entries)
            {
                const auto& entry = item.second;
                if (entry.terrain)
                    ++result.terrainGrids;
                if (!entry.bytes)
                    continue;
                ++result.tiles;
                result.bytes += entry.bytes;
                if (!entry.terrain)
                {
                    ++result.noTerrainTiles;
                    result.noTerrainBytes += entry.bytes;
                }
            }
            return result;
        }
    };

    inline TileLedger& Tiles()
    {
        // Process-lifetime diagnostic state: core singletons can destroy grids
        // during static teardown. Never run the ledger destructor before them.
        static TileLedger* ledger = new TileLedger;
        return *ledger;
    }

    inline std::array<std::atomic<int64_t>, ObjectKindCount>& Objects()
    {
        static auto* counts = [] {
            auto* result = new std::array<std::atomic<int64_t>, ObjectKindCount>;
            for (auto& counter : *result)
                counter.store(0, std::memory_order_relaxed);
            return result;
        }();
        return *counts;
    }

    inline void Count(ObjectKind kind, int delta)
    {
        Objects()[kind].fetch_add(delta, std::memory_order_relaxed);
    }

    inline int64_t CountOf(ObjectKind kind)
    {
        return Objects()[kind].load(std::memory_order_relaxed);
    }
}
#endif
