#include "Json.hpp"

#include <cstdio>

namespace sts::json
{
    namespace
    {
        constexpr int kMaxDepth = 64;

        void skipBlanks(std::string_view t, size_t& i)
        {
            while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) ++i;
        }

        void appendUtf8(std::string& out, unsigned cp)
        {
            if (cp < 0x80) out.push_back(static_cast<char>(cp));
            else if (cp < 0x800)
            {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            else if (cp < 0x10000)
            {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            else
            {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }

        bool hex4(std::string_view t, size_t i, unsigned& value)
        {
            if (i + 4 > t.size()) return false;
            value = 0;
            for (size_t k = 0; k < 4; ++k)
            {
                const char c = t[i + k];
                unsigned digit;
                if (c >= '0' && c <= '9') digit = static_cast<unsigned>(c - '0');
                else if (c >= 'a' && c <= 'f') digit = static_cast<unsigned>(c - 'a') + 10;
                else if (c >= 'A' && c <= 'F') digit = static_cast<unsigned>(c - 'A') + 10;
                else return false;
                value = value * 16 + digit;
            }
            return true;
        }

        // Reads a string from its opening quotation mark; out may be nullptr.
        bool quotedString(std::string_view t, size_t& i, std::string* out)
        {
            if (i >= t.size() || t[i] != '"') return false;
            ++i;
            while (i < t.size())
            {
                const char c = t[i++];
                if (c == '"') return true;
                if (static_cast<unsigned char>(c) < 0x20) return false;
                if (c != '\\')
                {
                    if (out) out->push_back(c);
                    continue;
                }
                if (i >= t.size()) return false;
                const char e = t[i++];
                char replacement = 0;
                switch (e)
                {
                case '"': replacement = '"'; break;
                case '\\': replacement = '\\'; break;
                case '/': replacement = '/'; break;
                case 'b': replacement = '\b'; break;
                case 'f': replacement = '\f'; break;
                case 'n': replacement = '\n'; break;
                case 'r': replacement = '\r'; break;
                case 't': replacement = '\t'; break;
                case 'u':
                {
                    unsigned cp = 0;
                    if (!hex4(t, i, cp)) return false;
                    i += 4;
                    if (cp >= 0xD800 && cp < 0xDC00)   // surrogate pair
                    {
                        unsigned low = 0;
                        if (i + 6 > t.size() || t[i] != '\\' || t[i + 1] != 'u' || !hex4(t, i + 2, low)
                            || low < 0xDC00 || low > 0xDFFF)
                            return false;
                        i += 6;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    }
                    if (out) appendUtf8(*out, cp);
                    continue;
                }
                default: return false;
                }
                if (out) out->push_back(replacement);
            }
            return false;
        }

        bool value(std::string_view t, size_t& i, int depth);

        bool container(std::string_view t, size_t& i, int depth, char closing, bool withKeys)
        {
            ++i;
            skipBlanks(t, i);
            if (i < t.size() && t[i] == closing) { ++i; return true; }
            for (;;)
            {
                skipBlanks(t, i);
                if (withKeys)
                {
                    if (!quotedString(t, i, nullptr)) return false;
                    skipBlanks(t, i);
                    if (i >= t.size() || t[i] != ':') return false;
                    ++i;
                }
                if (!value(t, i, depth + 1)) return false;
                skipBlanks(t, i);
                if (i >= t.size()) return false;
                if (t[i] == closing) { ++i; return true; }
                if (t[i] != ',') return false;
                ++i;
            }
        }

        // Skips a value of any kind.
        bool value(std::string_view t, size_t& i, int depth)
        {
            if (depth > kMaxDepth) return false;
            skipBlanks(t, i);
            if (i >= t.size()) return false;
            const char c = t[i];
            if (c == '"') return quotedString(t, i, nullptr);
            if (c == '{') return container(t, i, depth, '}', true);
            if (c == '[') return container(t, i, depth, ']', false);
            for (const std::string_view word : { std::string_view("true"), std::string_view("false"),
                                                 std::string_view("null") })
                if (t.substr(i, word.size()) == word) { i += word.size(); return true; }
            const size_t begin = i;
            while (i < t.size() && ((t[i] >= '0' && t[i] <= '9') || t[i] == '-' || t[i] == '+' || t[i] == '.'
                                    || t[i] == 'e' || t[i] == 'E'))
                ++i;
            return i > begin;
        }
    }

    std::string quoted(std::string_view text)
    {
        std::string out;
        out.reserve(text.size() + 2);
        out.push_back('"');
        for (const char c : text)
        {
            switch (c)
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20)
                {
                    char buffer[8];
                    std::snprintf(buffer, sizeof buffer, "\\u%04x", static_cast<unsigned>(c));
                    out += buffer;
                }
                else out.push_back(c);
            }
        }
        out.push_back('"');
        return out;
    }

    bool parse(std::string_view t, std::map<std::string, std::string>& fields)
    {
        fields.clear();
        size_t i = 0;
        skipBlanks(t, i);
        if (i >= t.size() || t[i] != '{') return false;
        ++i;
        skipBlanks(t, i);
        if (i < t.size() && t[i] == '}') { ++i; skipBlanks(t, i); return i == t.size(); }
        for (;;)
        {
            skipBlanks(t, i);
            std::string key;
            if (!quotedString(t, i, &key)) return false;
            skipBlanks(t, i);
            if (i >= t.size() || t[i] != ':') return false;
            ++i;
            skipBlanks(t, i);
            const size_t begin = i;
            if (!value(t, i, 1)) return false;
            fields[key] = std::string(t.substr(begin, i - begin));
            skipBlanks(t, i);
            if (i >= t.size()) return false;
            if (t[i] == '}') { ++i; break; }
            if (t[i] != ',') return false;
            ++i;
        }
        skipBlanks(t, i);
        return i == t.size();
    }

    bool asText(std::string_view raw, std::string& out)
    {
        out.clear();
        size_t i = 0;
        return quotedString(raw, i, &out) && i == raw.size();
    }

    bool asNumber(std::string_view raw, long long& out)
    {
        if (raw.empty() || raw.size() > 18) return false;
        size_t i = 0;
        const bool minus = raw[0] == '-';
        if (minus) ++i;
        if (i >= raw.size()) return false;
        long long n = 0;
        for (; i < raw.size(); ++i)
        {
            if (raw[i] < '0' || raw[i] > '9') return false;
            n = n * 10 + (raw[i] - '0');
        }
        out = minus ? -n : n;
        return true;
    }
}
