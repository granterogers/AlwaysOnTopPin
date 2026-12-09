#pragma once
#include <string>
#include <vector>

// Minimal JSON reader, enough for the GitHub releases API: objects, arrays, strings (UTF-8,
// with escapes), numbers, booleans and null. Read-only; no serialization.
namespace json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0;
    std::string string;
    std::vector<Value> items;     // array elements, or object values (parallel to keys)
    std::vector<std::string> keys; // object keys

    // Object member by key, or nullptr.
    const Value* Get(const char* key) const;
    // String member by key, or nullptr if missing or not a string.
    const std::string* GetString(const char* key) const;
};

// Parses a complete JSON document. Returns false on malformed input.
bool Parse(const std::string& text, Value& out);

} // namespace json
