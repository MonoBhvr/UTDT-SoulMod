#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

#include "SoulMod/ModPackage.hpp"

namespace YYTK { struct YYTKInterface; }

namespace SoulMod {

struct FontRegistration {
    std::string fontName;
    std::string fontAssetPath;
    int32_t assignedFontId = -1;
    std::string modId;
    int size = 10;
    bool bold = false;
    bool italic = false;
    int first = 32;
    int last = 55203;
    FontMetrics metrics;

    bool operator==(const FontRegistration&) const = default;
};

enum class FontMetricError {
    None,
    AdvanceOutOfRange,
    WidthOutOfRange,
    LineHeightOutOfRange,
    OffsetYOutOfRange,
};

class FontManager {
public:
    struct State {
        std::unordered_map<std::string, std::string> fontRedirects;
        std::unordered_map<int32_t, std::string> resolvedFontRedirects;
        std::unordered_map<std::string, FontRegistration> virtualFonts;
        std::unordered_map<int32_t, FontMetrics> appliedFontMetrics;
        int32_t nextVirtualFontId = 1000;
    };

    static FontManager& Instance();

    void RegisterFontRedirect(const std::string& targetFontName, const std::string& replacementFontName, const std::string& modId);
    FontMetricError RegisterVirtualFont(FontRegistration registration);

    bool BindFontRedirects(const std::function<std::optional<int32_t>(const std::string&)>& resolveFontIndex);
    std::optional<std::string> GetRedirectedFontName(int32_t originalFontId) const;
    std::optional<FontRegistration> GetVirtualFontRegistration(const std::string& fontName) const;
    std::optional<FontMetrics> GetAppliedFontMetrics(int32_t fontId) const;
    int32_t GetVirtualFontId(const std::string& fontName) const;
    int32_t EnsureVirtualFontId(const std::string& fontName, YYTK::YYTKInterface& toolkit);
    int32_t EnsureVirtualFontId(const std::string& fontName,
        const std::function<std::optional<int32_t>(const FontRegistration&)>& createFont);

    size_t GetFontCount() const;
    State CaptureState() const;
    void RestoreState(State state);
    void Clear();

private:
    FontManager() = default;
    ~FontManager() = default;

    std::unordered_map<std::string, std::string> m_fontRedirects; // original -> target
    std::unordered_map<int32_t, std::string> m_resolvedFontRedirects;
    std::unordered_map<std::string, FontRegistration> m_virtualFonts; // fontName -> metadata
    std::unordered_map<int32_t, FontMetrics> m_appliedFontMetrics;
    mutable std::mutex m_mutex;
    int32_t m_nextVirtualFontId = 1000;
};

} // namespace SoulMod
