#ifndef LV_JSON_H
#define LV_JSON_H

#include <map>
#include <string>
#include <vector>

namespace LV
{

/**
 * @brief A JSON value: just enough to read and write project files.
 */
class Json
{
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() noexcept = default;
    Json(bool v) noexcept : m_type(Type::Bool), m_bool(v) {}
    Json(double v) noexcept : m_type(Type::Number), m_number(v) {}
    Json(int v) noexcept : Json(double(v)) {}
    Json(long v) noexcept : Json(double(v)) {}
    Json(long long v) noexcept : Json(double(v)) {}
    Json(unsigned long v) noexcept : Json(double(v)) {}
    Json(const char *v) : m_type(Type::String), m_string(v) {}
    Json(const std::string &v) : m_type(Type::String), m_string(v) {}

    static Json Array() { Json j; j.m_type = Type::Array; return j; }
    static Json Object() { Json j; j.m_type = Type::Object; return j; }

    /// Parses @p text. On failure returns a Null value and sets @p error.
    static Json Parse(const std::string &text, std::string &error);

    /// Indented text.
    std::string dump() const;

    Type type() const noexcept { return m_type; }
    bool isObject() const noexcept { return m_type == Type::Object; }
    bool isArray() const noexcept { return m_type == Type::Array; }

    /// The value as a number, bool or string, or @p fallback if it's of another type.
    double number(double fallback = 0.0) const noexcept { return m_type == Type::Number ? m_number : fallback; }
    bool boolean(bool fallback = false) const noexcept { return m_type == Type::Bool ? m_bool : fallback; }
    std::string string(const std::string &fallback = {}) const { return m_type == Type::String ? m_string : fallback; }

    /// The items of an array (empty for anything else).
    const std::vector<Json> &items() const noexcept { return m_items; }
    void push(Json value) { m_items.emplace_back(std::move(value)); }

    /// A member of an object (a Null value if missing or not an object).
    const Json &operator[](const std::string &key) const noexcept;
    void set(const std::string &key, Json value);

private:
    Type m_type { Type::Null };
    bool m_bool { false };
    double m_number { 0.0 };
    std::string m_string;
    std::vector<Json> m_items;
    std::vector<std::pair<std::string, Json>> m_members; // In insertion order
    void write(std::string &out, int indent) const;
};

}

#endif
