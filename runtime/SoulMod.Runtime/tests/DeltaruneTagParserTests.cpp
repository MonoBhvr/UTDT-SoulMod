#include "SoulMod/DeltaruneTagParser.hpp"
#include "SoulMod/JsonValidator.hpp"

#include <cstddef>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

int failures = 0;

void Require(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::string ReadAll(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream contents;
    contents << input.rdbuf();
    return contents.str();
}

bool IsUtf8Boundary(const std::string_view text, const std::size_t offset) {
    if (offset == 0 || offset == text.size()) return true;
    const unsigned char byte = static_cast<unsigned char>(text[offset]);
    return (byte & 0xC0U) != 0x80U;
}

const SoulMod::JsonValue* RequiredField(
    const SoulMod::JsonValue& object,
    const std::string& name,
    const SoulMod::JsonType type,
    const std::string& caseName) {
    const SoulMod::JsonValue* field = object.Find(name);
    Require(field != nullptr && field->type == type, caseName + " must have a typed " + name + " field");
    return field != nullptr && field->type == type ? field : nullptr;
}

void VerifyCase(const std::string& name, const std::string& input, const std::string& expectedVisible) {
    const std::vector<SoulMod::DeltaruneTextToken> tokens = SoulMod::ParseDeltaruneTags(input);
    Require(SoulMod::SerializeDeltaruneTags(tokens) == input, name + " must round-trip byte-identically");
    Require(SoulMod::ExtractVisibleDeltaruneText(tokens) == expectedVisible,
        name + " must produce the expected visible text");

    std::size_t expectedOffset = 0;
    for (const SoulMod::DeltaruneTextToken& token : tokens) {
        Require(!token.source.empty(), name + " must not contain empty tokens");
        Require(token.byteOffset == expectedOffset, name + " tokens must cover the source contiguously");
        Require(token.byteOffset + token.source.size() <= input.size(), name + " token must stay in source bounds");
        if (token.byteOffset + token.source.size() <= input.size()) {
            Require(input.substr(token.byteOffset, token.source.size()) == token.source,
                name + " token source must be preserved exactly");
        }
        Require(IsUtf8Boundary(input, token.byteOffset), name + " token start must be a UTF-8 boundary");
        Require(IsUtf8Boundary(input, token.byteOffset + token.source.size()),
            name + " token end must be a UTF-8 boundary");
        expectedOffset += token.source.size();
    }
    Require(expectedOffset == input.size(), name + " tokens must preserve every input byte");

    const std::string prefixedInput = "\xED\x95\x9C" + input + "\xF0\x9F\x8C\x9F";
    const std::string prefixedVisible = "\xED\x95\x9C" + expectedVisible + "\xF0\x9F\x8C\x9F";
    const std::vector<SoulMod::DeltaruneTextToken> prefixed = SoulMod::ParseDeltaruneTags(prefixedInput);
    Require(SoulMod::SerializeDeltaruneTags(prefixed) == prefixedInput,
        name + " property variant must round-trip around multibyte text");
    Require(SoulMod::ExtractVisibleDeltaruneText(prefixed) == prefixedVisible,
        name + " property variant must preserve multibyte visible text");
}

void TestGoldenCorpus() {
    SoulMod::JsonValue corpus;
    std::string error;
    const std::string fixtureText = ReadAll(SOULMOD_DELTARUNE_TAG_FIXTURE);
    Require(!fixtureText.empty(), "golden corpus must be readable and non-empty");
    if (!SoulMod::ParseJson(fixtureText, corpus, error)) {
        Require(false, "golden corpus must be valid JSON: " + error);
        return;
    }
    Require(corpus.type == SoulMod::JsonType::Array, "golden corpus root must be an array");
    Require(corpus.arrayValues.size() >= 25, "golden corpus must contain at least 25 cases");

    for (const SoulMod::JsonValue& entry : corpus.arrayValues) {
        Require(entry.type == SoulMod::JsonType::Object, "each golden corpus entry must be an object");
        if (entry.type != SoulMod::JsonType::Object) continue;
        const SoulMod::JsonValue* name = RequiredField(entry, "name", SoulMod::JsonType::String, "corpus entry");
        const std::string caseName = name == nullptr ? "unnamed corpus entry" : name->stringValue;
        const SoulMod::JsonValue* input = RequiredField(entry, "input", SoulMod::JsonType::String, caseName);
        const SoulMod::JsonValue* visible = RequiredField(entry, "visible", SoulMod::JsonType::String, caseName);
        if (input != nullptr && visible != nullptr) VerifyCase(caseName, input->stringValue, visible->stringValue);
    }
}

void TestTokenKindsAndUnknownPayloads() {
    using SoulMod::DeltaruneTextTokenKind;
    const auto tokens = SoulMod::ParseDeltaruneTags("\\c^3%%%&\\M7text");
    const std::vector<DeltaruneTextTokenKind> expected = {
        DeltaruneTextTokenKind::Color,
        DeltaruneTextTokenKind::Delay,
        DeltaruneTextTokenKind::PageBreak,
        DeltaruneTextTokenKind::Newline,
        DeltaruneTextTokenKind::ForcedBreak,
        DeltaruneTextTokenKind::Portrait,
        DeltaruneTextTokenKind::Text,
    };
    std::vector<DeltaruneTextTokenKind> actual;
    for (const auto& token : tokens) actual.push_back(token.kind);
    Require(actual == expected, "recognized controls must retain their ordered token families");

    const std::string unknown = "before\\qpayload\\MZafter\\";
    const auto unknownTokens = SoulMod::ParseDeltaruneTags(unknown);
    Require(SoulMod::SerializeDeltaruneTags(unknownTokens) == unknown,
        "unknown and malformed backslash payloads must round-trip");
    Require(SoulMod::ExtractVisibleDeltaruneText(unknownTokens) == unknown,
        "unknown and malformed backslash payloads must remain visible");
}

void TestDroppedControlMutationIsDetected() {
    const std::string input = "first%second";
    auto tokens = SoulMod::ParseDeltaruneTags(input);
    for (auto token = tokens.begin(); token != tokens.end(); ++token) {
        if (token->kind == SoulMod::DeltaruneTextTokenKind::Newline) {
            tokens.erase(token);
            break;
        }
    }
    Require(SoulMod::SerializeDeltaruneTags(tokens) != input,
        "dropping a percent token must violate the round-trip contract");
}

}

int main() {
    TestGoldenCorpus();
    TestTokenKindsAndUnknownPayloads();
    TestDroppedControlMutationIsDetected();
    if (failures != 0) return 1;
    std::cout << "RESULT: PASS (DELTARUNE tag golden corpus and round-trip properties)\n";
    return 0;
}
