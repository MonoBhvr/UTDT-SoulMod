#include "SoulMod/DeltaruneTagParser.hpp"

#include <optional>

namespace SoulMod {
namespace {

struct Control {
    DeltaruneTextTokenKind kind;
    std::size_t size;
};

bool IsColorCode(const char code) {
    switch (code) {
    case 'c':
    case 'C':
    case 'y':
    case 'Y':
    case 'w':
    case 'W':
    case 'R':
        return true;
    default:
        return false;
    }
}

std::optional<Control> DetectControl(const std::string_view input, const std::size_t offset) {
    const char current = input[offset];
    if (current == '\\' && offset + 1 < input.size()) {
        if (IsColorCode(input[offset + 1])) {
            const bool hasSelector = input[offset + 1] == 'c' && offset + 2 < input.size() &&
                (input[offset + 2] == 'R' || input[offset + 2] == 'Y' ||
                 input[offset + 2] == 'B' || input[offset + 2] == 'W');
            return Control{ DeltaruneTextTokenKind::Color, hasSelector ? 3U : 2U };
        }
        if (input[offset + 1] == 'M' && offset + 2 < input.size() &&
            input[offset + 2] >= '0' && input[offset + 2] <= '9') {
            return Control{ DeltaruneTextTokenKind::Portrait, 3 };
        }
        return std::nullopt;
    }
    if (current == '^' && offset + 1 < input.size() &&
        input[offset + 1] >= '1' && input[offset + 1] <= '9') {
        return Control{ DeltaruneTextTokenKind::Delay, 2 };
    }
    if (current == '%') {
        return Control{
            offset + 1 < input.size() && input[offset + 1] == '%'
                ? DeltaruneTextTokenKind::PageBreak
                : DeltaruneTextTokenKind::Newline,
            offset + 1 < input.size() && input[offset + 1] == '%' ? 2U : 1U,
        };
    }
    if (current == '&') return Control{ DeltaruneTextTokenKind::ForcedBreak, 1 };
    return std::nullopt;
}

void PushText(
    std::vector<DeltaruneTextToken>& tokens,
    const std::string_view input,
    const std::size_t begin,
    const std::size_t end) {
    if (begin == end) return;
    tokens.push_back({ DeltaruneTextTokenKind::Text, std::string(input.substr(begin, end - begin)), begin });
}

}

std::vector<DeltaruneTextToken> ParseDeltaruneTags(const std::string_view input) {
    std::vector<DeltaruneTextToken> tokens;
    std::size_t textBegin = 0;
    std::size_t offset = 0;
    while (offset < input.size()) {
        const std::optional<Control> control = DetectControl(input, offset);
        if (!control.has_value()) {
            ++offset;
            continue;
        }
        PushText(tokens, input, textBegin, offset);
        tokens.push_back({ control->kind, std::string(input.substr(offset, control->size)), offset });
        offset += control->size;
        textBegin = offset;
    }
    PushText(tokens, input, textBegin, input.size());
    return tokens;
}

std::string SerializeDeltaruneTags(const std::vector<DeltaruneTextToken>& tokens) {
    std::size_t size = 0;
    for (const DeltaruneTextToken& token : tokens) size += token.source.size();
    std::string serialized;
    serialized.reserve(size);
    for (const DeltaruneTextToken& token : tokens) serialized += token.source;
    return serialized;
}

std::string ExtractVisibleDeltaruneText(const std::vector<DeltaruneTextToken>& tokens) {
    std::size_t size = 0;
    for (const DeltaruneTextToken& token : tokens) {
        if (token.kind == DeltaruneTextTokenKind::Text) size += token.source.size();
    }
    std::string visible;
    visible.reserve(size);
    for (const DeltaruneTextToken& token : tokens) {
        if (token.kind == DeltaruneTextTokenKind::Text) visible += token.source;
    }
    return visible;
}

std::string ExtractVisibleDeltaruneText(const std::string_view input) {
    return ExtractVisibleDeltaruneText(ParseDeltaruneTags(input));
}

}
