#include "Diagnostics/MMapPayloadReader.h"
#include <cassert>
#include <cstring>
#include <limits>

int main()
{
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
