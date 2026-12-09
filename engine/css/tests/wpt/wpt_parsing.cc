/* Runs the declaration cases that WPT's css/ *parsing pages state (test_valid_value / test_invalid_value),
   extracted by scripts/wpt_extract.py, against the engine's value grammars.
   usage: wpt_parsing <cases.tsv> [-v] [-f substring]
   A "valid" case passes when the engine accepts the value; an "invalid" one when it rejects it.
   Serialization is compared too (reported apart) when the value sets exactly one longhand. */
#include "../../src/values/longhands.h"
#include "../../src/parser/tokenizer.h"
#include "../../src/selectors/parse.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
using namespace veyra::css;

struct Tally { int pass = 0, fail = 0, ser_ok = 0, ser_bad = 0; };

int main(int argc, char **argv)
{
    if (argc < 2) { std::fprintf(stderr, "usage: wpt_parsing cases.tsv [-v] [-f substring]\n"); return 2; }
    if (argc == 4 && !std::strcmp(argv[1], "-p")) { /* one declaration: print what it sets */
        PropertyId id = property_by_name(argv[2]);
        std::string src = argv[3];
        Tokenizer tz(src);
        auto toks = tz.all();
        std::vector<Longhand> out;
        Context ctx;
        if (id == PropertyId::Invalid || !parse_declaration(id, toks.data(), toks.size(), ctx, out)) { std::puts("INVALID"); return 1; }
        for (auto &l : out) std::printf("[%s=%s] ", std::string(property_name(l.id)).c_str(), serialize(l.value).c_str());
        std::puts("");
        return 0;
    }
    if (argc == 3 && !std::strcmp(argv[1], "-s")) { /* one selector: print its serialization */
        std::string src = argv[2];
        Tokenizer tz(src);
        auto toks = tz.all();
        auto l = parse_selector_list(Stream(toks.data(), toks.size()), {});
        std::puts(l ? serialize(*l).c_str() : "INVALID");
        return l ? 0 : 1;
    }
    bool verbose = false;
    std::string filter;
    for (int i = 2; i < argc; i++) {
        if (!std::strcmp(argv[i], "-v")) verbose = true;
        else if (!std::strcmp(argv[i], "-f") && i + 1 < argc) filter = argv[++i];
    }
    std::ifstream in(argv[1]);
    std::string line;
    std::map<std::string, Tally> by_spec;
    Tally all, decl_total, sel_total;
    while (std::getline(in, line)) {
        std::vector<std::string> f;
        std::stringstream ss(line);
        std::string cell;
        while (std::getline(ss, cell, '\t')) f.push_back(cell);
        while (f.size() < 5) f.push_back("");
        if (!filter.empty() && f[1].find(filter) == std::string::npos) continue;
        bool want_valid = f[0] == "valid" || f[0] == "sel-valid";
        if (f[0].rfind("sel-", 0) == 0) { /* a selector list */
            size_t sl = f[1].find('/', 4);
            size_t e2 = f[1].find('/', sl + 1);
            Tally &st = by_spec["selectors " + f[1].substr(0, e2 == std::string::npos ? sl : e2)];
            std::string text = f[3];
            for (size_t p; (p = text.find("\\n")) != std::string::npos;) text.replace(p, 2, "\n");
            Tokenizer tz(text);
            auto toks = tz.all();
            SelectorParseOptions so;
            auto list = parse_selector_list(Stream(toks.data(), toks.size()), so);
            bool ok = list.has_value();
            if (ok == want_valid) { st.pass++; all.pass++; sel_total.pass++; }
            else {
                st.fail++; all.fail++; sel_total.fail++;
                if (verbose) std::printf("FAIL should %s: selector: %s  (%s)\n", want_valid ? "accept" : "reject", text.c_str(), f[1].c_str());
            }
            if (want_valid && ok) {
                std::string want = f[4].empty() ? text : f[4];
                std::string got = serialize(*list);
                if (got == want) { st.ser_ok++; all.ser_ok++; }
                else { st.ser_bad++; all.ser_bad++; if (verbose) std::printf("SER  selector: %s -> '%s', WPT says '%s'\n", text.c_str(), got.c_str(), want.c_str()); }
            }
            continue;
        }
        std::string prop = f[2], value = f[3];
        for (size_t p; (p = value.find("\\n")) != std::string::npos;) value.replace(p, 2, "\n");
        PropertyId id = property_by_name(prop);
        std::vector<Longhand> out;
        bool ok = false;
        if (id != PropertyId::Invalid) {
            Tokenizer tz(value);
            auto toks = tz.all();
            Context ctx;
            ok = parse_declaration(id, toks.data(), toks.size(), ctx, out);
        }
        size_t slash = f[1].find('/', 4);
        std::string spec = f[1].substr(0, f[1].find('/', slash + 1));
        Tally &t = by_spec[spec];
        if (ok == want_valid) { t.pass++; all.pass++; }
        else {
            t.fail++; all.fail++;
            if (verbose) std::printf("FAIL %s: %s: %s  (%s)\n", want_valid ? "should accept" : "should reject", prop.c_str(), value.c_str(), f[1].c_str());
        }
        if (want_valid && ok && out.size() == 1 && out[0].id == id) {
            std::string want = f[4].empty() ? value : f[4];
            if (serialize(out[0].value) == want) { t.ser_ok++; all.ser_ok++; }
            else {
                t.ser_bad++; all.ser_bad++;
                if (verbose) std::printf("SER  %s: %s -> '%s', WPT says '%s'\n", prop.c_str(), value.c_str(), serialize(out[0].value).c_str(), want.c_str());
            }
        }
    }
    for (auto &[spec, t] : by_spec)
        std::printf("%-28s %5d / %-5d %6.1f%%\n", spec.c_str(), t.pass, t.pass + t.fail, 100.0 * t.pass / std::max(1, t.pass + t.fail));
    std::printf("declarations %d of %d agree; selectors %d of %d agree\n", all.pass - sel_total.pass, all.pass + all.fail - sel_total.pass - sel_total.fail,
                sel_total.pass, sel_total.pass + sel_total.fail);
    std::printf("TOTAL %d of %d cases agree (%.1f%%); serialization identical for %d of %d single-longhand values\n", all.pass,
                all.pass + all.fail, 100.0 * all.pass / std::max(1, all.pass + all.fail), all.ser_ok, all.ser_ok + all.ser_bad);
    return 0;
}
