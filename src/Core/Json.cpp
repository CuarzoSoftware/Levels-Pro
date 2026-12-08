#include <Core/Json.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace LV
{

namespace
{

struct Parser
{
    const std::string &s;
    size_t i { 0 };
    std::string error;
    int depth { 0 };

    void ws() noexcept { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) i++; }
    bool fail(const char *what) { if (error.empty()) error = std::string(what) + " at byte " + std::to_string(i); return false; }

    bool string(std::string &out)
    {
        if (i >= s.size() || s[i] != '"')
            return fail("Expected a string");

        i++;

        while (i < s.size() && s[i] != '"')
        {
            if (s[i] != '\\')
            {
                out += s[i++];
                continue;
            }

            if (++i >= s.size())
                break;

            switch (s[i++])
            {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u':
            {
                if (i + 4 > s.size())
                    return fail("Bad escape");

                unsigned cp { unsigned(std::strtoul(s.substr(i, 4).c_str(), nullptr, 16)) };
                i += 4;

                // Surrogate pair
                if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u')
                {
                    const unsigned lo { unsigned(std::strtoul(s.substr(i + 2, 4).c_str(), nullptr, 16)) };
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    i += 6;
                }

                if (cp < 0x80) out += char(cp);
                else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
                else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
                break;
            }
            default: out += s[i - 1];
            }
        }

        if (i >= s.size())
            return fail("Unterminated string");

        i++;
        return true;
    }

    bool value(Json &out)
    {
        if (++depth > 64)
            return fail("Nested too deep");

        ws();

        if (i >= s.size())
            return fail("Unexpected end");

        bool ok { true };
        const char c { s[i] };

        if (c == '{')
        {
            out = Json::Object();
            i++;
            ws();

            if (i < s.size() && s[i] == '}')
                i++;
            else
                for (;;)
                {
                    std::string key;
                    Json member;
                    ws();

                    if (!string(key)) { ok = false; break; }
                    ws();
                    if (i >= s.size() || s[i++] != ':') { ok = fail("Expected ':'"); break; }
                    if (!value(member)) { ok = false; break; }
                    out.set(key, std::move(member));
                    ws();
                    if (i < s.size() && s[i] == ',') { i++; continue; }
                    if (i < s.size() && s[i] == '}') { i++; break; }
                    ok = fail("Expected ',' or '}'");
                    break;
                }
        }
        else if (c == '[')
        {
            out = Json::Array();
            i++;
            ws();

            if (i < s.size() && s[i] == ']')
                i++;
            else
                for (;;)
                {
                    Json item;

                    if (!value(item)) { ok = false; break; }
                    out.push(std::move(item));
                    ws();
                    if (i < s.size() && s[i] == ',') { i++; continue; }
                    if (i < s.size() && s[i] == ']') { i++; break; }
                    ok = fail("Expected ',' or ']'");
                    break;
                }
        }
        else if (c == '"')
        {
            std::string str;
            ok = string(str);
            out = Json(str);
        }
        else if (s.compare(i, 4, "true") == 0) { out = Json(true); i += 4; }
        else if (s.compare(i, 5, "false") == 0) { out = Json(false); i += 5; }
        else if (s.compare(i, 4, "null") == 0) { out = Json(); i += 4; }
        else
        {
            char *end {};
            const double v { std::strtod(s.c_str() + i, &end) };

            if (end == s.c_str() + i)
                ok = fail("Unexpected character");
            else
            {
                out = Json(v);
                i = size_t(end - s.c_str());
            }
        }

        depth--;
        return ok;
    }
};

void Quote(std::string &out, const std::string &s)
{
    out += '"';

    for (const char c : s)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\t': out += "\\t"; break;
        case '\r': out += "\\r"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20)
            {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            }
            else
                out += c;
        }
    }

    out += '"';
}

}

Json Json::Parse(const std::string &text, std::string &error)
{
    Parser p { text, 0, {}, 0 };
    Json out;

    if (!p.value(out))
    {
        error = p.error;
        return {};
    }

    p.ws();

    if (p.i != text.size())
    {
        error = "Trailing characters after the document";
        return {};
    }

    error.clear();
    return out;
}

const Json &Json::operator[](const std::string &key) const noexcept
{
    static const Json null;

    for (const auto &[k, v] : m_members)
        if (k == key)
            return v;

    return null;
}

void Json::set(const std::string &key, Json value)
{
    for (auto &[k, v] : m_members)
        if (k == key)
        {
            v = std::move(value);
            return;
        }

    m_members.emplace_back(key, std::move(value));
}

void Json::write(std::string &out, int indent) const
{
    const std::string pad(size_t(indent) * 2, ' '), inner(size_t(indent + 1) * 2, ' ');

    switch (m_type)
    {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += m_bool ? "true" : "false"; break;
    case Type::String: Quote(out, m_string); break;
    case Type::Number:
    {
        char buf[40];

        if (!std::isfinite(m_number))
            snprintf(buf, sizeof(buf), "null");
        else if (m_number == std::floor(m_number) && std::abs(m_number) < 9e15)
            snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(m_number));
        else
            snprintf(buf, sizeof(buf), "%.9g", m_number);

        out += buf;
        break;
    }
    case Type::Array:
        if (m_items.empty()) { out += "[]"; break; }
        out += "[\n";

        for (size_t i = 0; i < m_items.size(); i++)
        {
            out += inner;
            m_items[i].write(out, indent + 1);
            out += i + 1 < m_items.size() ? ",\n" : "\n";
        }

        out += pad + "]";
        break;
    case Type::Object:
        if (m_members.empty()) { out += "{}"; break; }
        out += "{\n";

        for (size_t i = 0; i < m_members.size(); i++)
        {
            out += inner;
            Quote(out, m_members[i].first);
            out += ": ";
            m_members[i].second.write(out, indent + 1);
            out += i + 1 < m_members.size() ? ",\n" : "\n";
        }

        out += pad + "}";
        break;
    }
}

std::string Json::dump() const
{
    std::string out;
    write(out, 0);
    out += '\n';
    return out;
}

}
