#include "PlayerLayer.h"
#include "Predictions.h"

#include <string.h>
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
    append(out, (const Byte*)&value, sizeof(value));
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
        const uint32_t size = read<uint32_t>(data + 8);
        uint64_t id = read<uint64_t>(record);

        result.emplace(id, Object{read<uint32_t>(file + 4 + 8 * i), id, data, size});
        record = data + size;
    }

    return result;
}

void appendClassFile(Bytes& result, const Byte* file, uint32_t size, const std::vector<Object>& additions)
{
    uint32_t oldCount = read<uint32_t>(file);
    uint32_t headerSize = 4 + 8 * oldCount;

    appendValue(result, oldCount + (uint32_t)additions.size());
    append(result, file + 4, headerSize - 4);

    for (const Object& object : additions) {
        appendValue(result, object.type);
        appendValue(result, 1u);
    }

    size_t records = result.size();
    append(result, file + headerSize, size - headerSize);

    for (const Object& object : additions) {
        appendValue(result, object.id ^ guestIdMask);
        append(result, object.data, object.size);
        if (predictions::sharedComponent(object.type)) {
            // GenericComponent's role: 0 = replicated, 2 = server only.
            // Both loads must register identical network component IDs.
            result[records + (object.data - (file + headerSize)) + 40] = 0;
            result[result.size() - object.size + 40] = 0;
        }
    }
}
}

Bytes addGuest(const Bytes& retail, Mode mode)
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

    if (!CryptHashCertificate2(L"SHA256", 0, nullptr, retail.data(), (DWORD)retail.size(), digest, &length) ||
        length != sizeof(expected) || memcmp(digest, expected, sizeof(expected)) != 0)
        return {};

    const Byte* archive = retail.data();
    const Byte* index = archive + retail.size() - read<uint32_t>(archive + 4);
    const Byte* file = archive + 8;
    const Byte* entry = index + 4;
    const uint32_t componentSize = read<uint32_t>(entry);
    const Byte* entityFile = file + componentSize;

    std::unordered_map<uint64_t, Object> entities = objectsById(entityFile);
    const Object& player = entities.at(jesse);

    // Use the packaged empty, parentless entity base so the guest does not
    // run Jesse's campaign script or take ownership of her attachment socket.
    const Object& empty = entities.at(0x1884fb8e738f409c); // shared layer's first scriptless timeline
    Bytes guest(player.data, player.data + 20);

    append(guest, empty.data + 20, read<uint32_t>(empty.data + 28));

    size_t matrix = guest.size();
    size_t oldMatrix = 20 + read<uint32_t>(player.data + 28);

    append(guest, player.data + oldMatrix, player.size - oldMatrix);

    // A 3x4 matrix and a length-prefixed type name precede the component IDs.
    Byte* typeName = guest.data() + matrix + 48;
    Byte* componentList = typeName + 4 + read<uint32_t>(typeName);
    uint32_t count = read<uint32_t>(componentList);

    std::unordered_map<uint64_t, Object> components = objectsById(file);
    std::vector<Object> additions;
    Bytes guestFaction;

    for (uint32_t i = 0; i < count; ++i) {
        Byte* ref = componentList + 4 + 8 * i;
        uint64_t id = read<uint64_t>(ref);

        additions.push_back(components.at(id));
        Object& copy = additions.back();

        if (mode == deathmatch && copy.type == 0x9FE1F040) { // content::FactionComponent
            // The packaged faction table assigns player=0 and Hiss=1.
            // Use opposing factions for the two placed Jesses in this mode.
            guestFaction.assign(copy.data, copy.data + copy.size);
            guestFaction[48] = 1;
            copy.data = guestFaction.data();
        }

        id ^= guestIdMask;
        memcpy(ref, &id, sizeof(id));
    }

    // Retail binary content versions: leaderboard 0, deathmatch 2, survival 1.
    // Use the two placed Jesses; the optional spawn archetype is empty.
    constexpr uint32_t magic = 0xD34DB33F;
    Bytes rules[2];

    if (mode == deathmatch || mode == survival) {
        const size_t list = componentList - guest.data();

        for (size_t i = 0; i < 2; ++i) {
            uint32_t type = 0xDFAC3115; // leaderboard
            uint32_t version = 0;
            uint32_t size = 52;

            if (i != 0) {
                if (mode == deathmatch) {
                    type = 0xE7BAB1E0;
                    version = 2;
                    size += 28;
                } else {
                    type = 0x603CBD78;
                    version = 1;
                    size += 20;
                }
            }

            const uint32_t header[] = {magic, 2, size, type, version, magic, 2, 28, 0x055F03B7, 4, 2, magic};

            append(rules[i], (const Byte*)header, sizeof(header));

            if (i != 0) {
                appendValue(rules[i], (uint64_t)0); // archetype ID
                appendValue(rules[i], 0u); // empty reference names
                appendValue(rules[i], 0u);

                if (mode == deathmatch) {
                    appendValue(rules[i], 10.0f); // despawn delay
                    appendValue(rules[i], 5.0f);  // respawn delay
                    appendValue(rules[i], 10u);   // kills to win
                } else {
                    appendValue(rules[i], 2u);    // minimum players
                }
            }

            appendValue(rules[i], magic);

            uint64_t id = ((uint64_t)type << 16) | 0x40E3;
            const Byte* ref = (const Byte*)&id;

            guest.insert(guest.begin() + list + 4 + 8 * count, ref, ref + sizeof(id));
            ++count;
            additions.push_back({type, id ^ guestIdMask, rules[i].data(), size});
        }

        memcpy(guest.data() + list, &count, sizeof(count));
    }

    uint32_t guestSize = (uint32_t)guest.size();

    memcpy(guest.data() + 8, &guestSize, sizeof(guestSize));

    Bytes result(archive, file);
    Bytes newIndex(index, archive + retail.size());

    for (uint32_t i = 0; i < read<uint32_t>(index); ++i) {
        uint32_t size = read<uint32_t>(entry);
        size_t start = result.size();

        if (i == 0) {
            appendClassFile(result, file, size, additions);
        } else if (i == 1) {
            appendClassFile(result, file, size, {{player.type, jesse, guest.data(), guestSize}});
        } else if (i == 4) {
            // cid_entitybatch.bin: include the guest in activation and teardown.
            uint32_t entityCount = read<uint32_t>(file + 48);
            uint32_t endOfIDs = 52 + 8 * entityCount;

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

        uint32_t newSize = (uint32_t)(result.size() - start);

        memcpy(newIndex.data() + (entry - index), &newSize, sizeof(newSize));

        file += size;
        entry += 8 + read<uint32_t>(entry + 4);
    }

    append(result, newIndex.data(), newIndex.size());

    return result;
}
}
