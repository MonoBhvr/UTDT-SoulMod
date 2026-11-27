#include "SoulMod/GlobalJsonEpoch.hpp"
#include "SoulMod/JsonValidator.hpp"
#include "SoulMod/PackageValidation.hpp"
#include "SoulMod/StringManager.hpp"

#include <YYToolkit/YYTK_Shared.hpp>

#include <map>
#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

namespace SoulMod {
namespace {

bool ParseStringWrites(
    const std::string& json,
    std::vector<StringWrite>& writes,
    std::string& error) {
    JsonValue document;
    if (!ParseJson(json, document, error)) return false;
    if (document.type != JsonType::Object) {
        error = "global language JSON must be an object";
        return false;
    }
    writes.reserve(document.objectValues.size());
    for (const auto& [key, value] : document.objectValues) {
        if (value.type != JsonType::String) {
            error = "global language JSON entry must be a string: " + key;
            return false;
        }
        writes.push_back({ key, value.stringValue });
    }
    std::sort(writes.begin(), writes.end(), [](const StringWrite& left, const StringWrite& right) {
        return left.key < right.key;
    });
    return true;
}

class YYToolkitJsonGlobalHost final : public JsonGlobalHost {
public:
    YYToolkitJsonGlobalHost(YYTK::YYTKInterface& toolkit, const JsonGlobalLoad& load) : interface_(toolkit), load_(load) {}

    JsonReadiness IsReady(const std::string_view name, std::string& error) override {
        const YYTK::RValue exists = interface_.CallBuiltin("variable_global_exists", { YYTK::RValue(name) });
        if (exists.m_Kind == YYTK::VALUE_UNDEFINED) { error = "variable_global_exists returned undefined"; return JsonReadiness::Failed; }
        // An absent target is creatable, not unready: the language selector
        // (global.lang) is already proven by the caller, and
        // variable_global_set creates the global on write. Waiting would pin
        // the epoch Pending forever at checkpoints (chapter-select menu)
        // where the game has not created lang_map yet.
        return JsonReadiness::Ready;
    }
    bool ReadVerifiedJson(std::string& json, std::string& error) override {
        std::ifstream input(load_.assetPath, std::ios::binary);
        if (!input) { error = "cannot open global JSON asset"; return false; }
        std::ostringstream bytes; bytes << input.rdbuf(); json = bytes.str();
        return !input.bad() && VerifySha256File(load_.assetPath, load_.assetSha256, error);
    }
    bool DecodeJson(const std::string_view json, std::string& error) override {
        decoded_ = interface_.CallBuiltin("json_decode", { YYTK::RValue(json) });
        if (decoded_.m_Kind != YYTK::VALUE_UNDEFINED) return true;
        error = "json_decode returned undefined";
        return false;
    }
    bool Snapshot(const std::string_view name, std::string& error) override {
        const std::string global(name);
        const YYTK::RValue value = interface_.CallBuiltin("variable_global_get", { YYTK::RValue(global) });
        if (value.m_Kind == YYTK::VALUE_UNDEFINED) {
            // Absent global: record a creation marker so apply can publish
            // it and rollback can undo the creation. This is not a failure:
            // the write path creates the global.
            (void)error;
            created_.insert(global);
            return true;
        }
        snapshots_.emplace(global, value);
        return true;
    }
    bool WriteDecoded(const std::string_view name, std::string& error) override { return Set(name, decoded_, error); }
    bool Restore(const std::string_view name, std::string& error) override {
        const std::string global(name);
        if (created_.contains(global)) {
            // Undo a creation: nothing existed before, so restore the
            // closest representable absence. variable_global_set cannot
            // delete a global; setting undefined makes native lookups fall
            // back instead of reading unpublished content.
            return Set(global, YYTK::RValue(), error);
        }
        const auto snapshot = snapshots_.find(global);
        if (snapshot == snapshots_.end()) { error = "global snapshot missing"; return false; }
        return Set(snapshot->first, snapshot->second, error);
    }
    void ClearTransaction() override { snapshots_.clear(); created_.clear(); decoded_ = YYTK::RValue(); }

private:
    bool Set(const std::string_view name, const YYTK::RValue& value, std::string& error) {
        const std::string global(name);
        interface_.CallBuiltin("variable_global_set", { YYTK::RValue(global), value });
        const YYTK::RValue observed = interface_.CallBuiltin("variable_global_get", { YYTK::RValue(global) });
        if (observed.m_Kind == value.m_Kind && observed.ToDouble() == value.ToDouble()) return true;
        error = "global write verification mismatch";
        return false;
    }
    YYTK::YYTKInterface& interface_;
    const JsonGlobalLoad& load_;
    YYTK::RValue decoded_;
    std::map<std::string, YYTK::RValue> snapshots_;
    std::set<std::string> created_;
};

}

JsonEpochState JsonEpoch::State() const {
    return state_.load();
}

void JsonEpoch::RestoreState(const JsonEpochState state) {
    state_.store(state);
}

void JsonEpoch::RestorePublishedStrings(std::vector<JsonStringEntry> entries, std::string modId) {
    publishedStrings_ = std::move(entries);
    publisherModId_ = std::move(modId);
}

const std::vector<JsonStringEntry>& JsonEpoch::PublishedStrings() const {
    return publishedStrings_;
}

const std::string& JsonEpoch::PublisherModId() const {
    return publisherModId_;
}

bool JsonEpoch::Deactivate() {
    JsonEpochState current = state_.load();
    while (current != JsonEpochState::Applying) {
        if (current == JsonEpochState::Applied) {
            if (!state_.compare_exchange_weak(current, JsonEpochState::Applying)) continue;
            std::vector<StringWrite> writes;
            writes.reserve(publishedStrings_.size());
            for (const JsonStringEntry& entry : publishedStrings_) writes.push_back({ entry.key, entry.value });
            StringManager::Instance().SetStringsVisible(writes, publisherModId_, false);
            StringManager::Instance().UnregisterStrings(writes, publisherModId_);
            publishedStrings_.clear();
            publisherModId_.clear();
            state_.store(JsonEpochState::Inactive);
            return true;
        }
        if (state_.compare_exchange_weak(current, JsonEpochState::Inactive)) {
            return current != JsonEpochState::Inactive;
        }
    }
    return false;
}

JsonApplyResult JsonEpoch::Apply(const JsonGlobalLoad& load, JsonGlobalHost& host, std::string& error) {
    error.clear();
    JsonEpochState inactive = JsonEpochState::Inactive;
    state_.compare_exchange_strong(inactive, JsonEpochState::Pending);
    JsonEpochState expected = JsonEpochState::Pending;
    if (!state_.compare_exchange_strong(expected, JsonEpochState::Applying)) {
        if (expected == JsonEpochState::Applied) return JsonApplyResult::AlreadyApplied;
        if (expected == JsonEpochState::Failed) return JsonApplyResult::Failed;
        return JsonApplyResult::AlreadyApplying;
    }

    std::vector<std::string_view> names;
    names.reserve(load.mirrors.size() + 1);
    names.push_back(load.target);
    for (const std::string& mirror : load.mirrors) names.push_back(mirror);
    for (const std::string_view name : names) {
        const JsonReadiness readiness = host.IsReady(name, error);
        if (readiness == JsonReadiness::Ready) continue;
        host.ClearTransaction();
        if (readiness == JsonReadiness::NotReady) {
            state_.store(JsonEpochState::Pending);
            return JsonApplyResult::NotReady;
        }
        state_.store(JsonEpochState::Failed);
        return JsonApplyResult::Failed;
    }

    std::string json;
    if (!host.ReadVerifiedJson(json, error) || !host.DecodeJson(json, error)) {
        host.ClearTransaction();
        state_.store(JsonEpochState::Failed);
        return JsonApplyResult::Failed;
    }
    std::vector<StringWrite> stringWrites;
    if (!ParseStringWrites(json, stringWrites, error)) {
        host.ClearTransaction();
        state_.store(JsonEpochState::Failed);
        return JsonApplyResult::Failed;
    }
    for (const std::string_view name : names) {
        if (host.Snapshot(name, error)) continue;
        host.ClearTransaction();
        state_.store(JsonEpochState::Failed);
        return JsonApplyResult::Failed;
    }

    std::vector<std::string_view> written;
    for (const std::string_view name : names) {
        if (host.WriteDecoded(name, error)) {
            written.push_back(name);
            continue;
        }
        if (std::find(written.begin(), written.end(), name) == written.end()) written.push_back(name);
        for (auto it = written.rbegin(); it != written.rend(); ++it) {
            std::string rollbackError;
            if (!host.Restore(*it, rollbackError) && error.empty()) error = rollbackError;
        }
        host.ClearTransaction();
        state_.store(JsonEpochState::Failed);
        return JsonApplyResult::Failed;
    }

    const std::optional<StringConflict> conflict = StringManager::Instance().RegisterStrings(stringWrites, load.modId, false);
    if (conflict) {
        for (auto it = written.rbegin(); it != written.rend(); ++it) {
            std::string rollbackError;
            if (!host.Restore(*it, rollbackError) && error.empty()) error = rollbackError;
        }
        if (error.empty()) {
            error = "duplicate string key " + conflict->key + " between mods " +
                conflict->existingModId + " and " + conflict->incomingModId;
        }
        host.ClearTransaction();
        state_.store(JsonEpochState::Failed);
        return JsonApplyResult::Failed;
    }
    publishedStrings_.clear();
    publishedStrings_.reserve(stringWrites.size());
    for (const StringWrite& write : stringWrites) publishedStrings_.push_back({ write.key, write.replacementText });
    publisherModId_ = load.modId;
    host.ClearTransaction();
    state_.store(JsonEpochState::Applied);
    StringManager::Instance().SetStringsVisible(stringWrites, load.modId, true);
    return JsonApplyResult::Applied;
}

JsonApplyResult ApplyVerifiedGlobalJson(JsonEpoch& epoch, const JsonGlobalLoad& load, YYTK::YYTKInterface& toolkit, std::string& error) {
    YYToolkitJsonGlobalHost host(toolkit, load);
    return epoch.Apply(load, host, error);
}

}
