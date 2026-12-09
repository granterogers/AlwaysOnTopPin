#include "Json.h"
#include <cstdlib>
#include <cstring>

namespace json {

const Value* Value::Get(const char* key) const {
    if (type != Type::Object) return nullptr;
    for (size_t i = 0; i < keys.size(); ++i) {
        if (keys[i] == key) return &items[i];
    }
    return nullptr;
}

const std::string* Value::GetString(const char* key) const {
    const Value* v = Get(key);
    return v && v->type == Type::String ? &v->string : nullptr;
}

namespace {

constexpr int kMaxDepth = 64;

class Parser {
public:
    Parser(const char* p, const char* end) : m_p(p), m_end(end) {}

    bool ParseDocument(Value& out) {
        if (m_end - m_p >= 3 && std::memcmp(m_p, "\xEF\xBB\xBF", 3) == 0) m_p += 3; // UTF-8 BOM
        SkipSpace();
        if (!ParseValue(out, 0)) return false;
        SkipSpace();
        return m_p == m_end;
    }

private:
    void SkipSpace() {
        while (m_p < m_end && (*m_p == ' ' || *m_p == '\t' || *m_p == '\n' || *m_p == '\r')) ++m_p;
    }

    bool Literal(const char* word) {
        size_t n = std::strlen(word);
        if (static_cast<size_t>(m_end - m_p) < n || std::memcmp(m_p, word, n) != 0) return false;
        m_p += n;
        return true;
    }

    bool ParseValue(Value& out, int depth) {
        if (depth > kMaxDepth || m_p >= m_end) return false;
        switch (*m_p) {
            case '{': return ParseObject(out, depth);
            case '[': return ParseArray(out, depth);
            case '"': out.type = Value::Type::String; return ParseString(out.string);
            case 't': out.type = Value::Type::Bool; out.boolean = true; return Literal("true");
            case 'f': out.type = Value::Type::Bool; out.boolean = false; return Literal("false");
            case 'n': out.type = Value::Type::Null; return Literal("null");
            default: return ParseNumber(out);
        }
    }

    bool ParseObject(Value& out, int depth) {
        out.type = Value::Type::Object;
        ++m_p; // {
        SkipSpace();
        if (m_p < m_end && *m_p == '}') { ++m_p; return true; }
        for (;;) {
            SkipSpace();
            std::string key;
            if (m_p >= m_end || *m_p != '"' || !ParseString(key)) return false;
            SkipSpace();
            if (m_p >= m_end || *m_p != ':') return false;
            ++m_p;
            SkipSpace();
            out.keys.push_back(std::move(key));
            out.items.emplace_back();
            if (!ParseValue(out.items.back(), depth + 1)) return false;
            SkipSpace();
            if (m_p >= m_end) return false;
            if (*m_p == ',') { ++m_p; continue; }
            if (*m_p == '}') { ++m_p; return true; }
            return false;
        }
    }

    bool ParseArray(Value& out, int depth) {
        out.type = Value::Type::Array;
        ++m_p; // [
        SkipSpace();
        if (m_p < m_end && *m_p == ']') { ++m_p; return true; }
        for (;;) {
            SkipSpace();
            out.items.emplace_back();
            if (!ParseValue(out.items.back(), depth + 1)) return false;
            SkipSpace();
            if (m_p >= m_end) return false;
            if (*m_p == ',') { ++m_p; continue; }
            if (*m_p == ']') { ++m_p; return true; }
            return false;
        }
    }

    static int Hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool ParseHex4(unsigned& out) {
        if (m_end - m_p < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            int h = Hex(m_p[i]);
            if (h < 0) return false;
            out = (out << 4) | static_cast<unsigned>(h);
        }
        m_p += 4;
        return true;
    }

    static void AppendUtf8(std::string& s, unsigned cp) {
        if (cp < 0x80) {
            s += static_cast<char>(cp);
        } else if (cp < 0x800) {
            s += static_cast<char>(0xC0 | (cp >> 6));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            s += static_cast<char>(0xE0 | (cp >> 12));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            s += static_cast<char>(0xF0 | (cp >> 18));
            s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool ParseString(std::string& out) {
        ++m_p; // opening quote
        while (m_p < m_end) {
            char c = *m_p++;
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') { out += c; continue; }
            if (m_p >= m_end) return false;
            char e = *m_p++;
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp = 0;
                    if (!ParseHex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && m_end - m_p >= 6 && m_p[0] == '\\' && m_p[1] == 'u') {
                        m_p += 2;
                        unsigned lo = 0;
                        if (!ParseHex4(lo)) return false;
                        if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    bool ParseNumber(Value& out) {
        const char* start = m_p;
        while (m_p < m_end && (std::strchr("+-0123456789.eE", *m_p) != nullptr) && *m_p) ++m_p;
        if (m_p == start) return false;
        std::string token(start, m_p);
        char* endp = nullptr;
        out.type = Value::Type::Number;
        out.number = std::strtod(token.c_str(), &endp);
        return endp && *endp == '\0';
    }

    const char* m_p;
    const char* m_end;
};

} // namespace

bool Parse(const std::string& text, Value& out) {
    out = Value{};
    Parser parser(text.data(), text.data() + text.size());
    return parser.ParseDocument(out);
}

} // namespace json
