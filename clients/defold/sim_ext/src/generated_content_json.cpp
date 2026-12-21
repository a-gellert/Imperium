#include "content/json.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <set>

namespace sim::content {

namespace {
const Json& null_json() {
    static const Json kNull;
    return kNull;
}
const std::string& empty_string() {
    static const std::string kEmpty;
    return kEmpty;
}

class Parser {
public:
    explicit Parser(std::string_view text) : s_(text) {}

    foundation::Result<Json> parse_document() {
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF && static_cast<unsigned char>(s_[1]) == 0xBB &&
            static_cast<unsigned char>(s_[2]) == 0xBF) {
            pos_ = 3;
        }
        skip_ws();
        Json v;
        auto r = parse_value(v, 0);
        if (!r.ok()) return r.error();
        skip_ws();
        if (pos_ != s_.size()) {
            return error("trailing characters after JSON value");
        }
        return v;
    }

private:
    std::string_view s_;
    std::size_t pos_ = 0;

    foundation::Error error(const std::string& detail) const {
        std::string ptr = "byte " + std::to_string(pos_);
        return foundation::make_error(foundation::ErrorCode::ParseError, ptr, "json_syntax", detail);
    }

    void skip_ws() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) ++pos_;
    }

    foundation::Status parse_value(Json& out, int depth) {
        if (depth > 64) return foundation::Status::err(error("nesting too deep"));
        skip_ws();
        if (pos_ >= s_.size()) return foundation::Status::err(error("unexpected end of input"));
        const char c = s_[pos_];
        if (c == '{') return parse_object(out, depth);
        if (c == '[') return parse_array(out, depth);
        if (c == '"') {
            std::string str;
            auto st = parse_string(str);
            if (!st.ok()) return st;
            out = Json(std::move(str));
            return foundation::Status::success();
        }
        if (c == 't') return parse_literal("true", Json(true), out);
        if (c == 'f') return parse_literal("false", Json(false), out);
        if (c == 'n') return parse_literal("null", Json(nullptr), out);
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out);
        return foundation::Status::err(error(std::string("unexpected character '") + c + "'"));
    }

    foundation::Status parse_literal(const char* lit, Json v, Json& out) {
        const std::size_t n = std::string_view(lit).size();
        if (s_.substr(pos_, n) != lit) return foundation::Status::err(error("invalid literal"));
        pos_ += n;
        out = std::move(v);
        return foundation::Status::success();
    }

    foundation::Status parse_number(Json& out) {
        const std::size_t start = pos_;
        bool is_float = false;
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return foundation::Status::err(error("invalid number"));
        if (s_[pos_] == '0') {
            ++pos_;
        } else {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && s_[pos_] == '.') {
            is_float = true;
            ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return foundation::Status::err(error("invalid fraction"));
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') return foundation::Status::err(error("invalid exponent"));
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        const std::string token(s_.substr(start, pos_ - start));
        if (!is_float) {
            char* end = nullptr;
            errno = 0;
            const long long v = std::strtoll(token.c_str(), &end, 10);
            if (errno == 0 && end == token.c_str() + token.size()) {
                out = Json(static_cast<std::int64_t>(v));
                return foundation::Status::success();
            }
            // A double would silently round it (seeds, tokens): 64-bit unsigned values travel as strings.
            return foundation::Status::err(error("integer out of int64 range"));
        }
        char* end = nullptr;
        const double d = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size() || !std::isfinite(d)) return foundation::Status::err(error("invalid number"));
        out = Json(d);
        return foundation::Status::success();
    }

    static void append_utf8(std::string& out, std::uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(std::uint32_t& out) {
        if (pos_ + 4 > s_.size()) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s_[pos_ + i];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<std::uint32_t>(c - 'A' + 10);
            else return false;
        }
        pos_ += 4;
        return true;
    }

    foundation::Status parse_string(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return foundation::Status::err(error("expected string"));
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            const unsigned char c = static_cast<unsigned char>(s_[pos_++]);
            if (c == '"') return foundation::Status::success();
            if (c < 0x20) return foundation::Status::err(error("control character in string"));
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= s_.size()) break;
            const char esc = s_[pos_++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp = 0;
                    if (!parse_hex4(cp)) return foundation::Status::err(error("invalid unicode escape"));
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 2 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u') {
                            return foundation::Status::err(error("unpaired high surrogate"));
                        }
                        pos_ += 2;
                        std::uint32_t low = 0;
                        if (!parse_hex4(low) || low < 0xDC00 || low > 0xDFFF) {
                            return foundation::Status::err(error("invalid low surrogate"));
                        }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return foundation::Status::err(error("unpaired low surrogate"));
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: return foundation::Status::err(error("invalid escape"));
            }
        }
        return foundation::Status::err(error("unterminated string"));
    }

    foundation::Status parse_array(Json& out, int depth) {
        ++pos_;  // '['
        Json::Array arr;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            out = Json(std::move(arr));
            return foundation::Status::success();
        }
        for (;;) {
            Json v;
            auto st = parse_value(v, depth + 1);
            if (!st.ok()) return st;
            arr.push_back(std::move(v));
            skip_ws();
            if (pos_ >= s_.size()) return foundation::Status::err(error("unterminated array"));
            if (s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (s_[pos_] == ']') {
                ++pos_;
                out = Json(std::move(arr));
                return foundation::Status::success();
            }
            return foundation::Status::err(error("expected ',' or ']'"));
        }
    }

    foundation::Status parse_object(Json& out, int depth) {
        ++pos_;  // '{'
        Json::Object obj;
        std::set<std::string> seen;  // duplicate check without a scan per key
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            out = Json(std::move(obj));
            return foundation::Status::success();
        }
        for (;;) {
            skip_ws();
            std::string key;
            auto st = parse_string(key);
            if (!st.ok()) return st;
            if (!seen.insert(key).second) return foundation::Status::err(error("duplicate key '" + key + "'"));
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') return foundation::Status::err(error("expected ':'"));
            ++pos_;
            Json v;
            st = parse_value(v, depth + 1);
            if (!st.ok()) return st;
            obj.emplace_back(std::move(key), std::move(v));
            skip_ws();
            if (pos_ >= s_.size()) return foundation::Status::err(error("unterminated object"));
            if (s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (s_[pos_] == '}') {
                ++pos_;
                out = Json(std::move(obj));
                return foundation::Status::success();
            }
            return foundation::Status::err(error("expected ',' or '}'"));
        }
    }
};

void dump_string(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

void dump_value(const Json& v, std::string& out, int indent, int depth) {
    const bool pretty = indent >= 0;
    auto newline = [&](int d) {
        if (pretty) {
            out.push_back('\n');
            out.append(static_cast<std::size_t>(indent * d), ' ');
        }
    };
    switch (v.type()) {
        case Json::Type::Null: out += "null"; break;
        case Json::Type::Bool: out += v.as_bool() ? "true" : "false"; break;
        case Json::Type::Int: out += std::to_string(v.as_int()); break;
        case Json::Type::Double: {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.17g", v.as_number());
            out += buf;
            break;
        }
        case Json::Type::String: dump_string(v.as_string(), out); break;
        case Json::Type::Array: {
            const auto& arr = v.items();
            if (arr.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            for (std::size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) out.push_back(',');
                newline(depth + 1);
                dump_value(arr[i], out, indent, depth + 1);
            }
            newline(depth);
            out.push_back(']');
            break;
        }
        case Json::Type::Object: {
            const auto& obj = v.members();
            if (obj.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            for (std::size_t i = 0; i < obj.size(); ++i) {
                if (i > 0) out.push_back(',');
                newline(depth + 1);
                dump_string(obj[i].first, out);
                out += pretty ? ": " : ":";
                dump_value(obj[i].second, out, indent, depth + 1);
            }
            newline(depth);
            out.push_back('}');
            break;
        }
    }
}
}  // namespace

bool Json::as_bool(bool def) const {
    if (auto* p = std::get_if<bool>(&data_)) return *p;
    return def;
}

std::int64_t Json::as_int(std::int64_t def) const {
    if (auto* p = std::get_if<std::int64_t>(&data_)) return *p;
    if (auto* d = std::get_if<double>(&data_)) {
        if (std::isfinite(*d) && std::floor(*d) == *d && *d >= -9.0e18 && *d <= 9.0e18) return static_cast<std::int64_t>(*d);
    }
    return def;
}

double Json::as_number(double def) const {
    if (auto* d = std::get_if<double>(&data_)) return *d;
    if (auto* i = std::get_if<std::int64_t>(&data_)) return static_cast<double>(*i);
    return def;
}

const std::string& Json::as_string() const {
    if (auto* s = std::get_if<std::string>(&data_)) return *s;
    return empty_string();
}

std::size_t Json::size() const {
    if (auto* a = std::get_if<Array>(&data_)) return a->size();
    if (auto* o = std::get_if<Object>(&data_)) return o->size();
    return 0;
}

bool Json::empty() const { return size() == 0; }

const Json& Json::operator[](const std::string& key) const {
    if (auto* o = std::get_if<Object>(&data_)) {
        for (const auto& kv : *o) {
            if (kv.first == key) return kv.second;
        }
    }
    return null_json();
}

const Json* Json::find(const std::string& key) const {
    if (auto* o = std::get_if<Object>(&data_)) {
        for (const auto& kv : *o) {
            if (kv.first == key) return &kv.second;
        }
    }
    return nullptr;
}

void Json::set(const std::string& key, Json value) {
    if (!is_object()) data_ = Object{};
    auto& o = std::get<Object>(data_);
    for (auto& kv : o) {
        if (kv.first == key) {
            kv.second = std::move(value);
            return;
        }
    }
    o.emplace_back(key, std::move(value));
}

void Json::erase(const std::string& key) {
    if (!is_object()) return;
    auto& o = std::get<Object>(data_);
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (it->first == key) {
            o.erase(it);
            return;
        }
    }
}

const Json& Json::operator[](std::size_t index) const {
    if (auto* a = std::get_if<Array>(&data_)) {
        if (index < a->size()) return (*a)[index];
    }
    return null_json();
}

Json& Json::operator[](std::size_t index) { return std::get<Array>(data_)[index]; }

void Json::push_back(Json value) {
    if (!is_array()) data_ = Array{};
    std::get<Array>(data_).push_back(std::move(value));
}

const Json::Array& Json::items() const {
    static const Array kEmpty;
    if (auto* a = std::get_if<Array>(&data_)) return *a;
    return kEmpty;
}

Json::Array& Json::items() { return std::get<Array>(data_); }

const Json::Object& Json::members() const {
    static const Object kEmpty;
    if (auto* o = std::get_if<Object>(&data_)) return *o;
    return kEmpty;
}

Json::Object& Json::members() { return std::get<Object>(data_); }

foundation::Result<Json> Json::parse(std::string_view text) {
    Parser p(text);
    return p.parse_document();
}

std::string Json::dump(int indent) const {
    std::string out;
    dump_value(*this, out, indent, 0);
    return out;
}

}  // namespace sim::content
