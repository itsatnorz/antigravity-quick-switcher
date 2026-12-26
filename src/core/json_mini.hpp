#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace aqs {

struct JsonValue {
    static constexpr int kMaxDepth = 64;
    static constexpr size_t kMaxInputBytes = 16 * 1024 * 1024;
    static constexpr size_t kMaxTotalNodes = 50000;

    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool bool_val = false;
    double num_val = 0.0;
    std::string str_val;
    std::vector<JsonValue> arr_val;
    std::map<std::string, JsonValue> obj_val;

    static JsonValue make_null() { return JsonValue{}; }
    static JsonValue make_bool(bool b) {
        JsonValue v;
        v.type = Type::Bool;
        v.bool_val = b;
        return v;
    }
    static JsonValue make_number(double n) {
        JsonValue v;
        v.type = Type::Number;
        v.num_val = std::isfinite(n) ? n : 0.0;
        return v;
    }
    static JsonValue make_string(std::string s) {
        JsonValue v;
        v.type = Type::String;
        v.str_val = std::move(s);
        return v;
    }
    static JsonValue make_array() {
        JsonValue v;
        v.type = Type::Array;
        return v;
    }
    static JsonValue make_object() {
        JsonValue v;
        v.type = Type::Object;
        return v;
    }

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_number() const { return type == Type::Number; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    const JsonValue* get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj_val.find(key);
        if (it == obj_val.end()) return nullptr;
        return &it->second;
    }

    std::string get_string(const std::string& key, const std::string& def = "") const {
        const JsonValue* v = get(key);
        return (v && v->is_string()) ? v->str_val : def;
    }

    bool get_bool(const std::string& key, bool def = false) const {
        const JsonValue* v = get(key);
        return (v && v->is_bool()) ? v->bool_val : def;
    }

    double get_number(const std::string& key, double def = 0.0) const {
        const JsonValue* v = get(key);
        return (v && v->is_number() && std::isfinite(v->num_val)) ? v->num_val : def;
    }

    bool get_int64_checked(const std::string& key, int64_t& out,
                           int64_t min_val = std::numeric_limits<int64_t>::min(),
                           int64_t max_val = std::numeric_limits<int64_t>::max()) const {
        const JsonValue* v = get(key);
        if (!v || !v->is_number() || !std::isfinite(v->num_val)) return false;
        double d = v->num_val;
        constexpr double kMinI64 = -9223372036854775808.0;
        constexpr double kMaxI64 = 9223372036854774784.0;
        if (d < kMinI64 || d > kMaxI64) return false;
        int64_t iv = static_cast<int64_t>(d);
        if (iv < min_val || iv > max_val) return false;
        out = iv;
        return true;
    }

    bool get_uint64_checked(const std::string& key, uint64_t& out,
                            uint64_t max_val = std::numeric_limits<uint64_t>::max()) const {
        const JsonValue* v = get(key);
        if (!v || !v->is_number() || !std::isfinite(v->num_val) || v->num_val < 0.0) return false;
        constexpr double kMaxU64 = 18446744073709549568.0;
        if (v->num_val > kMaxU64) return false;
        uint64_t uv = static_cast<uint64_t>(v->num_val);
        if (uv > max_val) return false;
        out = uv;
        return true;
    }

    static std::string escape_string(const std::string& s) {
        std::string out;
        out.reserve(s.size() + 2);
        out.push_back('"');
        for (unsigned char c : s) {
            switch (c) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                        out += buf;
                    } else {
                        out.push_back(static_cast<char>(c));
                    }
                    break;
            }
        }
        out.push_back('"');
        return out;
    }

    std::string dump(int indent = 2, int current_indent = 0) const {
        std::string pad(static_cast<size_t>(current_indent), ' ');
        std::string next_pad(static_cast<size_t>(current_indent + indent), ' ');
        switch (type) {
            case Type::Null: return "null";
            case Type::Bool: return bool_val ? "true" : "false";
            case Type::Number: {
                if (!std::isfinite(num_val)) return "0";
                std::ostringstream oss;
                if (std::floor(num_val) == num_val && std::fabs(num_val) < 9e15) {
                    oss << static_cast<long long>(num_val);
                } else {
                    oss << std::setprecision(15) << num_val;
                }
                return oss.str();
            }
            case Type::String: return escape_string(str_val);
            case Type::Array: {
                if (arr_val.empty()) return "[]";
                std::string out = "[\n";
                for (size_t i = 0; i < arr_val.size(); ++i) {
                    out += next_pad + arr_val[i].dump(indent, current_indent + indent);
                    if (i + 1 < arr_val.size()) out += ",";
                    out += "\n";
                }
                out += pad + "]";
                return out;
            }
            case Type::Object: {
                if (obj_val.empty()) return "{}";
                std::string out = "{\n";
                size_t i = 0;
                for (const auto& kv : obj_val) {
                    out += next_pad + escape_string(kv.first) + ": " +
                           kv.second.dump(indent, current_indent + indent);
                    if (++i < obj_val.size()) out += ",";
                    out += "\n";
                }
                out += pad + "}";
                return out;
            }
        }
        return "null";
    }
};

class JsonParser {
    const std::string& src_;
    size_t pos_ = 0;
    size_t nodes_ = 0;

    void count_node() {
        if (++nodes_ > JsonValue::kMaxTotalNodes) {
            throw std::runtime_error("JSON node limit exceeded");
        }
    }

    void skip_ws() {
        while (pos_ < src_.size() &&
               (src_[pos_] == ' ' || src_[pos_] == '\t' ||
                src_[pos_] == '\r' || src_[pos_] == '\n')) {
            ++pos_;
        }
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0x10FFFF) {
            out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    uint32_t parse_hex4() {
        if (pos_ + 4 > src_.size()) throw std::runtime_error("Invalid unicode escape");
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
            else throw std::runtime_error("Invalid hex digit");
        }
        return val;
    }

    std::string parse_string() {
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            throw std::runtime_error("Expected '\"'");
        }
        ++pos_;
        std::string out;
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') return out;
            if (c == '\\') {
                if (pos_ >= src_.size()) throw std::runtime_error("Unterminated escape");
                char e = src_[pos_++];
                switch (e) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = parse_hex4();
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= src_.size() &&
                            src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t low = parse_hex4();
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: throw std::runtime_error("Invalid escape sequence");
                }
            } else {
                out.push_back(c);
            }
        }
        throw std::runtime_error("Unterminated string");
    }

    JsonValue parse_value(int depth) {
        if (depth > JsonValue::kMaxDepth) {
            throw std::runtime_error("JSON nesting depth exceeded");
        }
        count_node();
        skip_ws();
        if (pos_ >= src_.size()) throw std::runtime_error("Unexpected end of JSON");
        char c = src_[pos_];
        if (c == '{') return parse_object(depth + 1);
        if (c == '[') return parse_array(depth + 1);
        if (c == '"') return JsonValue::make_string(parse_string());
        if (src_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            return JsonValue::make_bool(true);
        }
        if (src_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            return JsonValue::make_bool(false);
        }
        if (src_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            return JsonValue::make_null();
        }
        return parse_number();
    }

    JsonValue parse_number() {
        size_t start = pos_;
        if (pos_ < src_.size() && src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size() || (src_[pos_] < '0' || src_[pos_] > '9')) {
            throw std::runtime_error("Invalid number");
        }
        while (pos_ < src_.size() && (src_[pos_] >= '0' && src_[pos_] <= '9')) ++pos_;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || (src_[pos_] < '0' || src_[pos_] > '9')) {
                throw std::runtime_error("Invalid fraction");
            }
            while (pos_ < src_.size() && (src_[pos_] >= '0' && src_[pos_] <= '9')) ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || (src_[pos_] < '0' || src_[pos_] > '9')) {
                throw std::runtime_error("Invalid exponent");
            }
            while (pos_ < src_.size() && (src_[pos_] >= '0' && src_[pos_] <= '9')) ++pos_;
        }
        std::string sub = src_.substr(start, pos_ - start);
        char* endp = nullptr;
        double d = std::strtod(sub.c_str(), &endp);
        if (!endp || endp != sub.c_str() + sub.size() || !std::isfinite(d)) {
            throw std::runtime_error("Non-finite or invalid number");
        }
        return JsonValue::make_number(d);
    }

    JsonValue parse_array(int depth) {
        ++pos_; // '['
        JsonValue arr = JsonValue::make_array();
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return arr;
        }
        while (pos_ < src_.size()) {
            arr.arr_val.push_back(parse_value(depth));
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                return arr;
            }
            throw std::runtime_error("Expected ',' or ']'");
        }
        throw std::runtime_error("Unterminated array");
    }

    JsonValue parse_object(int depth) {
        ++pos_; // '{'
        JsonValue obj = JsonValue::make_object();
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return obj;
        }
        while (pos_ < src_.size()) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                throw std::runtime_error("Expected ':'");
            }
            ++pos_;
            obj.obj_val[std::move(key)] = parse_value(depth);
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                return obj;
            }
            throw std::runtime_error("Expected ',' or '}'");
        }
        throw std::runtime_error("Unterminated object");
    }

public:
    explicit JsonParser(const std::string& src) : src_(src) {}

    static JsonValue parse(const std::string& src) {
        JsonParser p(src);
        return p.parse();
    }

    JsonValue parse() {
        if (src_.size() > JsonValue::kMaxInputBytes) {
            throw std::runtime_error("JSON input size exceeded");
        }
        // Skip optional UTF-8 BOM (EF BB BF)
        if (src_.size() >= 3 &&
            static_cast<unsigned char>(src_[0]) == 0xEF &&
            static_cast<unsigned char>(src_[1]) == 0xBB &&
            static_cast<unsigned char>(src_[2]) == 0xBF) {
            pos_ = 3;
        }
        JsonValue val = parse_value(0);
        skip_ws();
        if (pos_ != src_.size()) {
            throw std::runtime_error("Trailing data after JSON value");
        }
        return val;
    }
};

inline bool parse_json(const std::string& text, JsonValue& out, std::string* err = nullptr) {
    try {
        JsonParser p(text);
        out = p.parse();
        return true;
    } catch (const std::exception& ex) {
        if (err) *err = ex.what();
        return false;
    }
}

} // namespace aqs
