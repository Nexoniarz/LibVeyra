/* Baseline: keyword lookup speed. Build with -O2, run, compare after changes. */
#include "../src/values/keywords.gen.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace veyra::css;

int main()
{
    std::vector<std::string> names;
    for (int i = 1; i < kValueIdCount; i++)
        names.emplace_back(value_name(static_cast<ValueId>(i)));
    const char *hot[] = { "block", "flex", "none", "auto", "inherit", "center", "solid", "bold", "relative", "absolute" };
    volatile unsigned sink = 0;
    const int rounds = 2000;
    auto t0 = std::chrono::steady_clock::now();
    for (int r = 0; r < rounds; r++)
        for (const std::string &n : names)
            sink = sink + static_cast<unsigned>(value_by_name(n));
    auto t1 = std::chrono::steady_clock::now();
    double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / (double(rounds) * names.size());
    auto t2 = std::chrono::steady_clock::now();
    for (int r = 0; r < rounds * 100; r++)
        for (const char *h : hot)
            sink = sink + static_cast<unsigned>(value_by_name(h));
    auto t3 = std::chrono::steady_clock::now();
    double nh = std::chrono::duration<double, std::nano>(t3 - t2).count() / (double(rounds) * 100 * 10);
    std::printf("all %zu keywords: %.1f ns/lookup;  10 common keywords: %.1f ns/lookup\n", names.size(), ns, nh);
    return 0;
}
