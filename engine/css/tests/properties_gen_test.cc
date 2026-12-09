#include "../src/properties/properties.gen.h"
#include <cstdio>
using namespace veyra::css;
int main()
{
    int fail = 0;
    auto chk = [&](bool ok, const char *what) { if (!ok) { fail++; std::printf("FAIL %s\n", what); } };
    for (unsigned i = 1; i < kPropertyCount; i++) {
        auto id = static_cast<PropertyId>(i);
        chk(property_by_name(property_name(id)) == id, "round trip");
    }
    chk(property_by_name("COLOR") == PropertyId::Color, "case");
    chk(property_by_name("-webkit-appearance") == PropertyId::Appearance, "alias");
    chk(property_by_name("nope") == PropertyId::Invalid, "unknown");
    chk(property_by_name("") == PropertyId::Invalid, "empty");
    chk(property_inherited(PropertyId::Color) && !property_inherited(PropertyId::Display), "inherited");
    chk(property_is_shorthand(PropertyId::Margin) && !property_is_shorthand(PropertyId::MarginTop), "shorthand");
    chk(property_longhands(PropertyId::Margin).size == 4 && *property_longhands(PropertyId::Margin).begin() == PropertyId::MarginTop, "longhands");
    std::printf("properties: %u ids, %d failures\n", kPropertyCount - 1, fail);
    return fail != 0;
}
