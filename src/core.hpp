#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace bd {
struct Branch { std::string name; std::wstring commit; };
std::vector<Branch> branches(std::string_view lines);
std::wstring quote(std::wstring_view arg);
bool ports_ok(int a, int b);
std::wstring local_url(int port);
}
