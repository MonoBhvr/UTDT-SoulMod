#pragma once

#include <string>
#include <unordered_map>
#include <mutex>
#include <optional>
#include <vector>

namespace SoulMod {

struct StringRegistration {
    std::string replacementText;
    std::string modId;
    bool visible = true;

    bool operator==(const StringRegistration&) const = default;
};

struct StringConflict {
    std::string key;
    std::string existingModId;
    std::string incomingModId;
};

struct StringWrite {
    std::string key;
    std::string replacementText;
};

class StringManager {
public:
    struct State {
        std::unordered_map<std::string, StringRegistration> entries;
    };

    static StringManager& Instance();

    std::optional<StringConflict> RegisterStringReplacement(
        const std::string& originalText,
        const std::string& replacementText,
        const std::string& modId);
    std::optional<StringConflict> RegisterStrings(
        const std::vector<StringWrite>& writes,
        const std::string& modId,
        bool visible = true);
    void SetStringsVisible(const std::vector<StringWrite>& writes, const std::string& modId, bool visible);
    void UnregisterStrings(const std::vector<StringWrite>& writes, const std::string& modId);
    std::optional<std::string> GetReplacement(const std::string& originalText) const;

    size_t GetReplacementCount() const;
    State CaptureState() const;
    void RestoreState(State state);
    void Clear();

private:
    StringManager() = default;
    ~StringManager() = default;

    std::unordered_map<std::string, StringRegistration> m_stringMap;
    mutable std::mutex m_mutex;
};

} // namespace SoulMod
