#include <YYToolkit/YYTK_Shared.hpp>

#include <mutex>
#include <unordered_map>

namespace YYTK {

namespace {

std::mutex stringsMutex;
std::unordered_map<const RValue*, std::string> strings;

}

RValue::RValue() = default;
RValue::RValue(const RValue& other) : RValue() { *this = other; }
RValue& RValue::operator=(const RValue& other) {
    if (this == &other) return *this;
    std::lock_guard<std::mutex> lock(stringsMutex);
    m_Pointer = other.m_Pointer;
    m_Flags = other.m_Flags;
    m_Kind = other.m_Kind;
    const auto value = strings.find(&other);
    if (value == strings.end()) strings.erase(this);
    else strings[this] = value->second;
    return *this;
}
RValue::~RValue() {
    std::lock_guard<std::mutex> lock(stringsMutex);
    strings.erase(this);
}
RValue::RValue(const std::string_view value) : RValue() {
    std::lock_guard<std::mutex> lock(stringsMutex);
    strings.emplace(this, value);
    m_Kind = VALUE_STRING;
}
RValue::RValue(const std::u8string_view value)
    : RValue(std::string_view(reinterpret_cast<const char*>(value.data()), value.size())) {}
RValue::RValue(bool value) : RValue() { m_i32 = value ? 1 : 0; m_Kind = VALUE_BOOL; }
double RValue::ToDouble() const { return m_Real; }
bool RValue::ToBoolean() const { return m_i32 != 0; }
std::string RValue::ToString() const {
    std::lock_guard<std::mutex> lock(stringsMutex);
    const auto value = strings.find(this);
    return value == strings.end() ? std::string() : value->second;
}

}
