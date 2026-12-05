#include "PlayerLayer.h"
#include <cstring>
#include <unordered_map>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>

namespace playerLayer {
namespace {
using Byte = unsigned char;

template<typename T>
T read(const Byte* p)
{
    T value;
    memcpy(&value, p, sizeof(value));
    return value;
}

void append(Bytes& out, const Byte* first, size_t count)
{
    out.insert(out.end(), first, first + count);
}

template<typename T>
void appendValue(Bytes& out, T value)
{
    append(out, reinterpret_cast<const Byte*>(&value), sizeof(value));
}

struct Object {
    uint32_t type;
    uint64_t id;
    const Byte* data;
    uint32_t size;
};

// The two class files in this layer store one object per type-table entry.
std::unordered_map<uint64_t, Object> objectsById(const Byte* file)
{
    const uint32_t count = read<uint32_t>(file);
    const Byte* record = file + 4 + 8 * count;
    std::unordered_map<uint64_t, Object> result;
    for (uint32_t i = 0; i < count; ++i) {
        const Byte* data = record + 8;
        const auto size = read<uint32_t>(data + 8);
        auto id = read<uint64_t>(record);
        result.emplace(id, Object{read<uint32_t>(file + 4 + 8 * i), id, data, size});
        record = data + size;
    }
    return result;
}

void appendClassFile(Bytes& result, const Byte* file, uint32_t size, const std::vector<Object>& additions)
{
    auto oldCount = read<uint32_t>(file);
    auto headerSize = 4 + 8 * oldCount;
    appendValue(result, oldCount + static_cast<uint32_t>(additions.size()));
    append(result, file + 4, headerSize - 4);
    for (const Object& object : additions) {
        appendValue(result, object.type);
        appendValue(result, 1u);
    }
    append(result, file + headerSize, size - headerSize);
    for (const Object& object : additions) {
        appendValue(result, object.id ^ guestIdMask);
        append(result, object.data, object.size);
    }
}
}

Bytes addGuest(const Bytes& retail)
{
    if (retail.size() != retailSize)
        return {};
    // The class and batch layouts below apply to this exact packaged asset.
    constexpr Byte expected[] = {
        0x95,0x7b,0x4d,0x9f,0x5f,0x5b,0xa3,0x1b,0x1e,0x89,0xc4,0xe8,0xe3,0xaf,0x06,0xaf,
        0xc2,0x95,0x15,0xbe,0x3f,0xa6,0xee,0xff,0x53,0x4e,0x32,0x8d,0x5e,0x09,0xaa,0xf0
    };
    Byte digest[sizeof(expected)];
    DWORD length = sizeof(digest);
    if (!CryptHashCertificate2(L"SHA256", 0, nullptr, retail.data(), static_cast<DWORD>(retail.size()), digest, &length) ||
        length != sizeof(expected) || memcmp(digest, expected, sizeof(expected)) != 0)
        return {};

    const Byte* archive = retail.data();
    const Byte* index = archive + retail.size() - read<uint32_t>(archive + 4);
    const Byte* file = archive + 8;
    const Byte* entry = index + 4;
    const uint32_t componentSize = read<uint32_t>(entry);
    const Byte* entityFile = file + componentSize;
    auto entities = objectsById(entityFile);
    const Object& player = entities.at(jesse);
    // Use the packaged empty, parentless entity base so the guest does not
    // run Jesse's campaign script or take ownership of her attachment socket.
    const Object& empty = entities.at(0x1884fb8e738f409c); // shared layer's first scriptless timeline
    Bytes guest(player.data, player.data + 20);
    append(guest, empty.data + 20, read<uint32_t>(empty.data + 28));
    size_t matrix = guest.size();
    size_t oldMatrix = 20 + read<uint32_t>(player.data + 28);
    append(guest, player.data + oldMatrix, player.size - oldMatrix);
    auto guestSize = static_cast<uint32_t>(guest.size());
    memcpy(guest.data() + 8, &guestSize, sizeof(guestSize));
    // A 3x4 matrix and a length-prefixed type name precede the component IDs.
    auto typeName = guest.data() + matrix + 48;
    auto componentList = typeName + 4 + read<uint32_t>(typeName);
    auto count = read<uint32_t>(componentList);
    auto components = objectsById(file);
    std::vector<Object> additions;
    for (uint32_t i = 0; i < count; ++i) {
        Byte* ref = componentList + 4 + 8 * i;
        auto id = read<uint64_t>(ref);
        additions.push_back(components.at(id));
        id ^= guestIdMask;
        memcpy(ref, &id, sizeof(id));
    }

    Bytes result(archive, file);
    Bytes newIndex(index, archive + retail.size());
    for (uint32_t i = 0; i < read<uint32_t>(index); ++i) {
        auto size = read<uint32_t>(entry);
        auto start = result.size();
        if (i == 0) {
            appendClassFile(result, file, size, additions);
        } else if (i == 1) {
            appendClassFile(result, file, size, {{player.type, jesse, guest.data(), guestSize}});
        } else if (i == 4) {
            // cid_entitybatch.bin: include the guest in activation and teardown.
            uint32_t entityCount = read<uint32_t>(file + 48);
            auto endOfIDs = 52 + 8 * entityCount;
            append(result, file, 32);
            appendValue(result, read<uint32_t>(file + 32) + 8u);
            append(result, file + 36, 12);
            appendValue(result, entityCount + 1);
            append(result, file + 52, endOfIDs - 52);
            appendValue(result, guestJesse);
            append(result, file + endOfIDs, size - endOfIDs);
        } else {
            append(result, file, size);
        }
        auto newSize = static_cast<uint32_t>(result.size() - start);
        memcpy(newIndex.data() + (entry - index), &newSize, sizeof(newSize));
        file += size;
        entry += 8 + read<uint32_t>(entry + 4);
    }
    append(result, newIndex.data(), newIndex.size());
    return result;
}
}
