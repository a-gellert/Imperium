#pragma once
// Minimal ordered JSON DOM with a strict parser and deterministic serializer.
// Object member order is preserved as written; integers are kept exact.

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "foundation/result.hpp"

namespace sim::content {

class Json {
public:
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    using Array = std::vector<Json>;
    using Object = std::vector<std::pair<std::string, Json>>;

    Json() : data_(nullptr) {}
    Json(std::nullptr_t) : data_(nullptr) {}
    Json(bool v) : data_(v) {}
    Json(int v) : data_(static_cast<std::int64_t>(v)) {}
    Json(std::int64_t v) : data_(v) {}
    Json(double v) : data_(v) {}
    Json(const char* v) : data_(std::string(v)) {}
    Json(std::string v) : data_(std::move(v)) {}
    Json(Array v) : data_(std::move(v)) {}
    Json(Object v) : data_(std::move(v)) {}

    static Json make_array() { return Json(Array{}); }
    static Json make_object() { return Json(Object{}); }

    Type type() const { return static_cast<Type>(data_.index()); }
    bool is_null() const { return type() == Type::Null; }
    bool is_bool() const { return type() == Type::Bool; }
    bool is_int() const { return type() == Type::Int; }
    bool is_double() const { return type() == Type::Double; }
    bool is_number() const { return is_int() || is_double(); }
    bool is_string() const { return type() == Type::String; }
    bool is_array() const { return type() == Type::Array; }
    bool is_object() const { return type() == Type::Object; }

    bool as_bool(bool def = false) const;
    std::int64_t as_int(std::int64_t def = 0) const;
    double as_number(double def = 0.0) const;
    const std::string& as_string() const;

    std::size_t size() const;
    bool empty() const;

    // Object access. operator[] on a non-object returns a shared null value.
    const Json& operator[](const std::string& key) const;
    const Json& operator[](const char* key) const { return (*this)[std::string(key)]; }
    const Json* find(const std::string& key) const;
    bool contains(const std::string& key) const { return find(key) != nullptr; }
    void set(const std::string& key, Json value);
    void erase(const std::string& key);

    // Array access / mutation.
    const Json& operator[](std::size_t index) const;
    Json& operator[](std::size_t index);
    const Json& operator[](int index) const { return (*this)[static_cast<std::size_t>(index)]; }
    Json& operator[](int index) { return (*this)[static_cast<std::size_t>(index)]; }
    void push_back(Json value);
    const Array& items() const;
    Array& items();

    const Object& members() const;
    Object& members();

    // Parses strict JSON (no comments/trailing commas). Optional UTF-8 BOM is skipped.
    static foundation::Result<Json> parse(std::string_view text);
    std::string dump(int indent = -1) const;

private:
    std::variant<std::nullptr_t, bool, std::int64_t, double, std::string, Array, Object> data_;
};

}  // namespace sim::content
