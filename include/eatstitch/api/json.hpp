#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <variant>
#include <vector>

namespace eatstitch::json {

class Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value>;

class Value {
public:
    enum class Type : uint8_t {
        Null = 0,
        Bool,
        Number,
        String,
        Array,
        Object
    };

    Value() : data_(std::monostate{}) {}
    Value(std::nullptr_t) : data_(std::monostate{}) {}
    Value(bool b) : data_(b) {}
    Value(int i) : data_(static_cast<double>(i)) {}
    Value(int64_t i) : data_(static_cast<double>(i)) {}
    Value(size_t i) : data_(static_cast<double>(i)) {}
    Value(float f) : data_(static_cast<double>(f)) {}
    Value(double d) : data_(d) {}
    Value(const char* s) : data_(std::string(s ? s : "")) {}
    Value(std::string s) : data_(std::move(s)) {}
    Value(Array a) : data_(std::move(a)) {}
    Value(Object o) : data_(std::move(o)) {}

    static Value array() { return Value(Array{}); }
    static Value object() { return Value(Object{}); }

    Type type() const noexcept { return static_cast<Type>(data_.index()); }
    bool is_null() const noexcept { return type() == Type::Null; }
    bool is_bool() const noexcept { return type() == Type::Bool; }
    bool is_number() const noexcept { return type() == Type::Number; }
    bool is_string() const noexcept { return type() == Type::String; }
    bool is_array() const noexcept { return type() == Type::Array; }
    bool is_object() const noexcept { return type() == Type::Object; }

    bool as_bool(bool fallback = false) const noexcept {
        if (auto* p = std::get_if<bool>(&data_)) return *p;
        return fallback;
    }

    double as_number(double fallback = 0.0) const noexcept {
        if (auto* p = std::get_if<double>(&data_)) return *p;
        return fallback;
    }

    float as_float(float fallback = 0.0f) const noexcept {
        return static_cast<float>(as_number(static_cast<double>(fallback)));
    }

    int as_int(int fallback = 0) const noexcept {
        return static_cast<int>(as_number(static_cast<double>(fallback)));
    }

    const std::string& as_string() const noexcept {
        static const std::string kEmpty;
        if (auto* p = std::get_if<std::string>(&data_)) return *p;
        return kEmpty;
    }

    std::string as_string_or(const std::string& fallback) const {
        if (auto* p = std::get_if<std::string>(&data_)) return *p;
        return fallback;
    }

    const Array& as_array() const noexcept {
        static const Array kEmpty;
        if (auto* p = std::get_if<Array>(&data_)) return *p;
        return kEmpty;
    }

    Array& as_array_mut() {
        if (!is_array()) data_ = Array{};
        return std::get<Array>(data_);
    }

    const Object& as_object() const noexcept {
        static const Object kEmpty;
        if (auto* p = std::get_if<Object>(&data_)) return *p;
        return kEmpty;
    }

    Object& as_object_mut() {
        if (!is_object()) data_ = Object{};
        return std::get<Object>(data_);
    }

    bool contains(const std::string& key) const noexcept {
        if (auto* obj = std::get_if<Object>(&data_)) {
            return obj->find(key) != obj->end();
        }
        return false;
    }

    const Value& get(const std::string& key) const noexcept {
        static const Value kNull;
        if (auto* obj = std::get_if<Object>(&data_)) {
            auto it = obj->find(key);
            if (it != obj->end()) return it->second;
        }
        return kNull;
    }

    Value& operator[](const std::string& key) {
        return as_object_mut()[key];
    }

    void push_back(Value v) {
        as_array_mut().push_back(std::move(v));
    }

    size_t size() const noexcept {
        if (auto* a = std::get_if<Array>(&data_)) return a->size();
        if (auto* o = std::get_if<Object>(&data_)) return o->size();
        return 0;
    }

private:
    std::variant<std::monostate, bool, double, std::string, Array, Object> data_;
};

struct ParseResult {
    bool ok = false;
    Value value;
    std::string error;
};

ParseResult parse(const std::string& input);
std::string stringify(const Value& value, bool pretty = false, int indent_spaces = 2);

} // namespace eatstitch::json
