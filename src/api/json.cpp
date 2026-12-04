#include "eatstitch/api/json.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace eatstitch::json {

namespace {

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    ParseResult run() {
        skip_ws();
        Value v;
        if (!parse_value(v)) {
            return {false, Value{}, error_};
        }
        skip_ws();
        if (pos_ != s_.size()) {
            return {false, Value{}, "Trailing characters after JSON value"};
        }
        return {true, std::move(v), ""};
    }

private:
    const std::string& s_;
    size_t pos_ = 0;
    std::string error_;
    int depth_ = 0;
    static constexpr int kMaxDepth = 64;

    void skip_ws() {
        while (pos_ < s_.size() &&
               (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool fail(const std::string& msg) {
        if (error_.empty()) error_ = msg;
        return false;
    }

    bool parse_value(Value& out) {
        skip_ws();
        if (pos_ >= s_.size()) return fail("Unexpected end of JSON input");
        if (++depth_ > kMaxDepth) return fail("JSON nesting depth exceeded");

        bool ok = false;
        char c = s_[pos_];
        if (c == '{') ok = parse_object(out);
        else if (c == '[') ok = parse_array(out);
        else if (c == '"') {
            std::string str;
            ok = parse_string(str);
            if (ok) out = Value(std::move(str));
        } else if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = Value(true);
            ok = true;
        } else if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = Value(false);
            ok = true;
        } else if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = Value(nullptr);
            ok = true;
        } else if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            ok = parse_number(out);
        } else {
            ok = fail(std::string("Unexpected character in JSON: '") + c + "'");
        }

        --depth_;
        return ok;
    }

    bool parse_object(Value& out) {
        ++pos_; // '{'
        Object obj;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            out = Value(std::move(obj));
            return true;
        }
        while (pos_ < s_.size()) {
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != '"') {
                return fail("Expected string key in JSON object");
            }
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (pos_ >= s_.size() || s_[pos_] != ':') {
                return fail("Expected ':' after JSON object key");
            }
            ++pos_;
            Value val;
            if (!parse_value(val)) return false;
            obj[std::move(key)] = std::move(val);
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                out = Value(std::move(obj));
                return true;
            }
            return fail("Expected ',' or '}' in JSON object");
        }
        return fail("Unterminated JSON object");
    }

    bool parse_array(Value& out) {
        ++pos_; // '['
        Array arr;
        skip_ws();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            out = Value(std::move(arr));
            return true;
        }
        while (pos_ < s_.size()) {
            Value val;
            if (!parse_value(val)) return false;
            arr.push_back(std::move(val));
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                out = Value(std::move(arr));
                return true;
            }
            return fail("Expected ',' or ']' in JSON array");
        }
        return fail("Unterminated JSON array");
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0x10FFFF) {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(uint32_t& out) {
        if (pos_ + 4 > s_.size()) return fail("Truncated \\uXXXX escape");
        out = 0;
        for (int i = 0; i < 4; ++i) {
            char ch = s_[pos_++];
            out <<= 4;
            if (ch >= '0' && ch <= '9') out |= static_cast<uint32_t>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') out |= static_cast<uint32_t>(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') out |= static_cast<uint32_t>(ch - 'A' + 10);
            else return fail("Invalid hex digit in \\uXXXX escape");
        }
        return true;
    }

    bool parse_string(std::string& out) {
        ++pos_; // '"'
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return fail("Unterminated escape in JSON string");
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) return false;
                        // Handle UTF-16 surrogate pairs
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= s_.size() &&
                            s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t low = 0;
                            if (!parse_hex4(low)) return false;
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        return fail("Invalid escape character in JSON string");
                }
            } else {
                out.push_back(c);
            }
        }
        return fail("Unterminated JSON string");
    }

    bool parse_number(Value& out) {
        const char* start = s_.c_str() + pos_;
        char* endp = nullptr;
        double val = std::strtod(start, &endp);
        if (endp == start) return fail("Invalid JSON number");
        pos_ = static_cast<size_t>(endp - s_.c_str());
        out = Value(val);
        return true;
    }
};

void escape_string(std::ostringstream& oss, const std::string& s) {
    oss << '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\b': oss << "\\b"; break;
            case '\f': oss << "\\f"; break;
            case '\n': oss << "\\n"; break;
            case '\r': oss << "\\r"; break;
            case '\t': oss << "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    oss << buf;
                } else {
                    oss << static_cast<char>(c);
                }
                break;
        }
    }
    oss << '"';
}

void write_indent(std::ostringstream& oss, int level, int spaces) {
    for (int i = 0; i < level * spaces; ++i) oss << ' ';
}

void stringify_impl(std::ostringstream& oss, const Value& v, bool pretty, int indent, int level) {
    switch (v.type()) {
        case Value::Type::Null:
            oss << "null";
            break;
        case Value::Type::Bool:
            oss << (v.as_bool() ? "true" : "false");
            break;
        case Value::Type::Number: {
            double d = v.as_number();
            if (!std::isfinite(d)) {
                oss << "null";
            } else if (std::floor(d) == d && std::fabs(d) < 9.0e15) {
                oss << static_cast<int64_t>(d);
            } else {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.6g", d);
                oss << buf;
            }
            break;
        }
        case Value::Type::String:
            escape_string(oss, v.as_string());
            break;
        case Value::Type::Array: {
            const auto& arr = v.as_array();
            oss << '[';
            if (!arr.empty()) {
                for (size_t i = 0; i < arr.size(); ++i) {
                    if (i > 0) oss << ',';
                    if (pretty) {
                        oss << '\n';
                        write_indent(oss, level + 1, indent);
                    }
                    stringify_impl(oss, arr[i], pretty, indent, level + 1);
                }
                if (pretty) {
                    oss << '\n';
                    write_indent(oss, level, indent);
                }
            }
            oss << ']';
            break;
        }
        case Value::Type::Object: {
            const auto& obj = v.as_object();
            oss << '{';
            if (!obj.empty()) {
                size_t i = 0;
                for (const auto& [k, val] : obj) {
                    if (i++ > 0) oss << ',';
                    if (pretty) {
                        oss << '\n';
                        write_indent(oss, level + 1, indent);
                    }
                    escape_string(oss, k);
                    oss << (pretty ? ": " : ":");
                    stringify_impl(oss, val, pretty, indent, level + 1);
                }
                if (pretty) {
                    oss << '\n';
                    write_indent(oss, level, indent);
                }
            }
            oss << '}';
            break;
        }
    }
}

} // namespace

ParseResult parse(const std::string& input) {
    Parser p(input);
    return p.run();
}

std::string stringify(const Value& value, bool pretty, int indent_spaces) {
    std::ostringstream oss;
    stringify_impl(oss, value, pretty, indent_spaces, 0);
    return oss.str();
}

} // namespace eatstitch::json
