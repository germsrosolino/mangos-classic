#include "Diagnostics/MMapPayloadReader.h"
#include <cassert>
#include <cstring>
#include <limits>
#ifndef DT_POLYREF64
#define DT_POLYREF64
#endif
#include "../dep/recastnavigation/Detour/Include/DetourNavMesh.h"

static void TestClassicMapHeader()
{
    // MapBuilder sets maxPolys = 1 << DT_POLY_BITS and writes the
    // entire dtNavMeshParams struct. Under DT_POLYREF64 it is ignored.
    static_assert(DT_POLY_BITS == 31, "Update the fixture for a new Detour format");
    dtNavMeshParams params{};
    params.tileWidth = params.tileHeight = 533.33333f;
    params.maxTiles = 1000;
    params.maxPolys = std::numeric_limits<int>::min();

    auto read = [&](const dtNavMeshParams& input, size_t bytes, bool ref64) {
        FILE* map = std::tmpfile();
        assert(map);
        assert(std::fwrite(&input, 1, bytes, map) == bytes);
        std::rewind(map);
        dtNavMeshParams output{};
        const bool ok = RealmMemory::ReadMapParams(map, output, ref64);
        if (ok)
        {
            assert(output.maxTiles == input.maxTiles);
            assert(output.maxPolys == input.maxPolys);
        }
        std::fclose(map);
        return ok;
    };

    assert(read(params, sizeof(params), true));
    assert(!read(params, sizeof(params), false));
    assert(!read(params, sizeof(params) - 1, true));
    params.maxTiles = 0;
    assert(read(params, sizeof(params), true));
    params.maxTiles = -1;
    assert(!read(params, sizeof(params), true));
    params.maxTiles = 1000;
    params.maxPolys = 0;
    assert(read(params, sizeof(params), true));
    params.maxPolys = 1024;
    assert(read(params, sizeof(params), false));
}


int main()
{
    TestClassicMapHeader();
    int allocations = 0, frees = 0;
    auto alloc = [&](size_t n) { ++allocations; return new unsigned char[n]; };
    auto release = [&](unsigned char* p) { ++frees; delete[] p; };
    FILE* file = std::tmpfile();
    assert(file);
    const char contents[] = "headerpayload";
    assert(std::fwrite(contents, 1, sizeof(contents), file) == sizeof(contents));
    constexpr long header = 6;
    const uint32_t payload = sizeof(contents) - header;
    auto seek = [&] { assert(std::fseek(file, header, SEEK_SET) == 0); };

    seek();
    {
        auto data = RealmMemory::ReadPayload(file, payload, 4, alloc, release);
        assert(data && std::memcmp(data.get(), contents + header, payload) == 0);
    }
    assert(allocations == 1 && frees == 1);
    seek();
    assert(!RealmMemory::ReadPayload(file, payload + 1, 4, alloc, release));
    seek();
    assert(!RealmMemory::ReadPayload(file, 1, 4, alloc, release));
    seek();
    assert(!RealmMemory::ReadPayload(file, std::numeric_limits<uint32_t>::max(), 4, alloc, release));
    assert(allocations == 1 && frees == 1);
    seek();
    auto owned = RealmMemory::ReadPayload(file, payload, 4, alloc, release);
    assert(owned);
    unsigned char* raw = owned.release();
    assert(frees == 1);
    release(raw);
    assert(allocations == 2 && frees == 2);
    std::fclose(file);
}
