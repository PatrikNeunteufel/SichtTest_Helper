// The small JSON reader and writer of the DLL (specification §4, "Frame").
//
// Only the top level of a message is read: key → raw text of the value. What lies
// below (the arguments of an action) the DLL passes on as text without
// interpreting it.

#pragma once

#include <map>
#include <string>
#include <string_view>

namespace sts::json
{
    // "…" with quotation marks, escaped for JSON. The input is UTF-8.
    std::string quoted(std::string_view text);

    // Takes an object apart. false if the text is no well-formed object.
    bool parse(std::string_view text, std::map<std::string, std::string>& fields);

    // Read the raw text of a value as a string; false if it is none.
    bool asText(std::string_view raw, std::string& out);
    // Raw text as an integer; false if it is none.
    bool asNumber(std::string_view raw, long long& out);
}
