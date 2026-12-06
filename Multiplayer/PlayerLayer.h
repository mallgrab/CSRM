#pragma once

#include <stddef.h>
#include <stdint.h>
#include <vector>

namespace playerLayer {

using Bytes = std::vector<unsigned char>;

constexpr size_t retailSize = 494770;
constexpr uint64_t jesse = 0x295cabe04e68409c;
constexpr uint64_t guestIdMask = 0x1000000000000000;
constexpr uint64_t guestJesse = jesse ^ guestIdMask;

enum Mode : uint8_t {
    cooperative = 1,
    deathmatch = 2,
    survival = 3
};

// Empty for any archive other than the supported gameworld_shared/entities.bin.
Bytes addGuest(const Bytes& retail, Mode mode);
}
