#ifndef MMAP_PAYLOAD_READER_H
#define MMAP_PAYLOAD_READER_H

#include <climits>
#include <cstdint>
#include <cstdio>
#include <memory>

namespace RealmMemory
{
    // Validate the outer file length and hold the allocation until ownership
    // is explicitly transferred to the navigation library by the caller.
    template<class Allocator, class Deleter>
    std::unique_ptr<unsigned char, Deleter> ReadPayload(
        FILE* file, uint32_t size, size_t minimumSize, Allocator allocate, Deleter release)
    {
        std::unique_ptr<unsigned char, Deleter> data(nullptr, release);
        if (!file || size < minimumSize || size > INT_MAX)
            return data;

        const long start = std::ftell(file);
        if (start < 0 || std::fseek(file, 0, SEEK_END) != 0)
            return data;
        const long end = std::ftell(file);
        if (end < start || static_cast<unsigned long>(end - start) < size ||
            std::fseek(file, start, SEEK_SET) != 0)
            return data;

        data.reset(allocate(size));
        if (!data || std::fread(data.get(), size, 1, file) != 1)
            data.reset();
        return data;
    }
}
#endif
