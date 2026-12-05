#include "core.hpp"
#include <iostream>

#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": failed: " << #x << '\n'; return 1; } } while (false)

int main() {
    const std::string a(40, 'a'), b(64, 'b');
    const auto list = bd::branches(a + "\tmain\r\n" + b + "\tfeature/cart\nwarning: blah\n" + std::string(40, 'z') + "\tbad\n");
    CHECK(list.size() == 2);
    CHECK(list[0].name == "main" && list[0].commit.size() == 40);
    CHECK(list[1].name == "feature/cart" && list[1].commit.size() == 64);
    CHECK(bd::branches(a + "\t").empty());
    CHECK(bd::ports_ok(5173, 5174));
    CHECK(!bd::ports_ok(5173, 5173));
    CHECK(!bd::ports_ok(80, 5173));
    CHECK(!bd::ports_ok(65536, 5173));
    CHECK(bd::local_url(5173) == L"http://127.0.0.1:5173/");
    CHECK(bd::local_url(-1).empty());
    CHECK(bd::quote(L"") == L"\"\"");
    CHECK(bd::quote(L"a b") == L"\"a b\"");
    CHECK(bd::quote(L"a\"b") == LR"("a\"b")");
    CHECK(bd::quote(LR"(C:\abc\)") == LR"("C:\abc\\")");
    std::cout << "13 BranchDeck core checks passed\n";
}
