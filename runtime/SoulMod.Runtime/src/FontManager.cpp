#include "SoulMod/FontManager.hpp"
#include "SoulMod/Logger.hpp"
#include <limits>
#include <sstream>
#include <YYToolkit/YYTK_Shared.hpp>

namespace SoulMod {

FontManager& FontManager::Instance() {
    static FontManager instance;
    return instance;
}

void FontManager::RegisterFontRedirect(const std::string& targetFontName, const std::string& replacementFontName, const std::string& modId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_fontRedirects[targetFontName] = replacementFontName;

    std::stringstream ss;
    ss << "Registered font redirect: [" << targetFontName << "] -> [" << replacementFontName << "] (Mod: " << modId << ")";
    Logger::Instance().Info(ss.str());
}

FontMetricError FontManager::RegisterVirtualFont(FontRegistration registration) {
    const FontMetrics& metrics = registration.metrics;
    if (metrics.advance < 1 || metrics.advance > std::numeric_limits<int16_t>::max()) return FontMetricError::AdvanceOutOfRange;
    if (metrics.width < 1 || metrics.width > std::numeric_limits<int16_t>::max()) return FontMetricError::WidthOutOfRange;
    if (metrics.lineHeight < 1 || metrics.lineHeight > std::numeric_limits<int16_t>::max()) return FontMetricError::LineHeightOutOfRange;
    if (metrics.offsetY < std::numeric_limits<int16_t>::min() || metrics.offsetY > std::numeric_limits<int16_t>::max()) return FontMetricError::OffsetYOutOfRange;
    std::lock_guard<std::mutex> lock(m_mutex);
    const std::string fontName = registration.fontName;
    m_virtualFonts[fontName] = std::move(registration);

    std::stringstream ss;
    ss << "Registered virtual font: [" << fontName << "] (Asset: " << m_virtualFonts.at(fontName).fontAssetPath
       << ", Mod: " << m_virtualFonts.at(fontName).modId << ")";
    Logger::Instance().Info(ss.str());
    return FontMetricError::None;
}

bool FontManager::BindFontRedirects(const std::function<std::optional<int32_t>(const std::string&)>& resolveFontIndex) {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::unordered_map<int32_t, std::string> resolved;
    for (const auto& [sourceName, replacementName] : m_fontRedirects) {
        const std::optional<int32_t> sourceId = resolveFontIndex(sourceName);
        if (!sourceId || !resolved.emplace(*sourceId, replacementName).second) return false;
    }
    m_resolvedFontRedirects = std::move(resolved);
    return true;
}

std::optional<std::string> FontManager::GetRedirectedFontName(const int32_t originalFontId) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_resolvedFontRedirects.find(originalFontId);
    return it == m_resolvedFontRedirects.end() ? std::nullopt : std::optional<std::string>(it->second);
}

std::optional<FontRegistration> FontManager::GetVirtualFontRegistration(const std::string& fontName) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_virtualFonts.find(fontName);
    return found == m_virtualFonts.end() ? std::nullopt : std::optional<FontRegistration>(found->second);
}

std::optional<FontMetrics> FontManager::GetAppliedFontMetrics(const int32_t fontId) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_appliedFontMetrics.find(fontId);
    return found == m_appliedFontMetrics.end() ? std::nullopt : std::optional<FontMetrics>(found->second);
}

int32_t FontManager::GetVirtualFontId(const std::string& fontName) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_virtualFonts.find(fontName);
    if (it != m_virtualFonts.end()) {
        return it->second.assignedFontId;
    }
    return -1;
}

int32_t FontManager::EnsureVirtualFontId(const std::string& fontName, YYTK::YYTKInterface& toolkit) {
    return EnsureVirtualFontId(fontName, [&toolkit](const FontRegistration& registration) -> std::optional<int32_t> {
        const YYTK::RValue result = toolkit.CallBuiltin("font_add", {
            YYTK::RValue(registration.fontAssetPath), YYTK::RValue(static_cast<double>(registration.size)), YYTK::RValue(registration.bold),
            YYTK::RValue(registration.italic), YYTK::RValue(static_cast<double>(registration.first)), YYTK::RValue(static_cast<double>(registration.last))
        });
        const double candidate = result.ToDouble();
        if (result.m_Kind == YYTK::VALUE_UNDEFINED || candidate < 0) return std::nullopt;
        const YYTK::RValue exists = toolkit.CallBuiltin("font_exists", { YYTK::RValue(candidate) });
        if (exists.m_Kind == YYTK::VALUE_UNDEFINED || !exists.ToBoolean()) return std::nullopt;
        return static_cast<int32_t>(candidate);
    });
}

int32_t FontManager::EnsureVirtualFontId(const std::string& fontName,
    const std::function<std::optional<int32_t>(const FontRegistration&)>& createFont) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_virtualFonts.find(fontName);
    if (found == m_virtualFonts.end()) return -1;
    if (found->second.assignedFontId >= 0) return found->second.assignedFontId;
    const std::optional<int32_t> candidate = createFont(found->second);
    if (!candidate || *candidate < 0) return -1;
    found->second.assignedFontId = *candidate;
    m_appliedFontMetrics[*candidate] = found->second.metrics;
    return found->second.assignedFontId;
}

size_t FontManager::GetFontCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_fontRedirects.size() + m_virtualFonts.size();
}

FontManager::State FontManager::CaptureState() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return { m_fontRedirects, m_resolvedFontRedirects, m_virtualFonts, m_appliedFontMetrics, m_nextVirtualFontId };
}

void FontManager::RestoreState(State state) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_fontRedirects = std::move(state.fontRedirects);
    m_resolvedFontRedirects = std::move(state.resolvedFontRedirects);
    m_virtualFonts = std::move(state.virtualFonts);
    m_appliedFontMetrics = std::move(state.appliedFontMetrics);
    m_nextVirtualFontId = state.nextVirtualFontId;
}

void FontManager::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_fontRedirects.clear();
    m_resolvedFontRedirects.clear();
    m_virtualFonts.clear();
    m_appliedFontMetrics.clear();
    m_nextVirtualFontId = 1000;
}

} // namespace SoulMod
