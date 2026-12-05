#include "core.hpp"
#include <algorithm>
#include <sstream>

namespace bd {
std::vector<Branch> branches(std::string_view lines) {
    std::vector<Branch> out;
    std::istringstream input{std::string(lines)};
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto sep = line.find('\t');
        if ((sep != 40 && sep != 64) || sep + 1 >= line.size()) continue;
        const auto hash = line.substr(0, sep);
        if (!std::all_of(hash.begin(), hash.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        })) continue;
        const auto name = line.substr(sep + 1);
        if (name.find_first_of("\t\r") != std::string::npos) continue;
        out.push_back({name, std::wstring(hash.begin(),hash.end())});
    }
    return out;
}

std::wstring quote(std::wstring_view arg) {
    std::wstring out(1, L'"');
    size_t slash = 0;
    for (auto c : arg) {
        if (c == L'\\') { ++slash; continue; }
        if (c == L'"') { out.append(2 * slash + 1, L'\\'); }
        else { out.append(slash, L'\\'); }
        slash = 0;
        out.push_back(c);
    }
    out.append(2 * slash, L'\\');
    out.push_back(L'"');
    return out;
}

bool ports_ok(int a, int b) {
    return a >= 1024 && a <= 65535 && b >= 1024 && b <= 65535 && a != b;
}

std::wstring local_url(int port) {
    if (port < 1024 || port > 65535) return {};
    return L"http://127.0.0.1:" + std::to_wstring(port) + L"/";
}
}
