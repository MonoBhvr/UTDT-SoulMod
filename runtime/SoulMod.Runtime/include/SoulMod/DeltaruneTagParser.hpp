#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace SoulMod {

enum class DeltaruneTextTokenKind {
    Text,
    Color,
    Delay,
    Newline,
    PageBreak,
    ForcedBreak,
    Portrait,
};

struct DeltaruneTextToken {
    DeltaruneTextTokenKind kind = DeltaruneTextTokenKind::Text;
    std::string source;
    std::size_t byteOffset = 0;

    bool operator==(const DeltaruneTextToken&) const = default;
};

std::vector<DeltaruneTextToken> ParseDeltaruneTags(std::string_view input);
std::string SerializeDeltaruneTags(const std::vector<DeltaruneTextToken>& tokens);
std::string ExtractVisibleDeltaruneText(const std::vector<DeltaruneTextToken>& tokens);
std::string ExtractVisibleDeltaruneText(std::string_view input);

}
