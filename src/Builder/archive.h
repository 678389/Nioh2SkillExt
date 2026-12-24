#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace n2 {
using Bytes = std::vector<std::uint8_t>;
using View = std::span<const std::uint8_t>;

struct Archive {
    Bytes main;
    Bytes sizes;
};

// The caller verifies the input and output files against the release manifest.
// The order index is already correct and is copied from the local game.
Archive rebuild(View original, View sizes, std::string_view recipe);
} // namespace n2
