#include "../src/parser/tokenizer.h"
#include <chrono>
#include <cstdio>
#include <string>
using namespace veyra::css;
int main()
{
    std::string css;
    for (int i = 0; i < 20000; i++)
        css += ".card-" + std::to_string(i) + " > a:hover, #id" + std::to_string(i) +
               " { color: #3377ff; margin: 0 auto 12.5px; background: url(img/a.png) /* c */; transition: opacity .2s ease-in-out; }\n";
    size_t tokens = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (int r = 0; r < 10; r++) {
        Tokenizer tz(css);
        for (Token t = tz.next(); t.type != TokenType::End; t = tz.next())
            tokens++;
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%.1f MB x10: %.1f ms (%.0f MB/s, %.0f Mtokens/s)\n", css.size() / 1e6, ms,
                css.size() * 10 / 1e6 / (ms / 1e3), tokens / 1e6 / (ms / 1e3));
}
