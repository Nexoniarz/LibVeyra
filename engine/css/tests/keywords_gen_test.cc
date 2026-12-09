/* Checks the generated keyword table: every name round-trips, lookup is
 * case-insensitive, unknown names are Invalid, mode rules hold. */
#include "../src/values/keywords.gen.h"

#include <cstdio>
#include <string>

using namespace veyra::css;

static int failures;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

int main()
{
    for (int i = 1; i < kValueIdCount; i++) {
        ValueId id = static_cast<ValueId>(i);
        std::string name(value_name(id));
        CHECK(!name.empty());
        CHECK(value_by_name(name) == id);
        std::string up = name;
        for (char &c : up) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
        CHECK(value_by_name(up) == id);
    }
    CHECK(value_by_name("") == ValueId::Invalid);
    CHECK(value_by_name("definitely-not-a-keyword") == ValueId::Invalid);
    CHECK(value_by_name(std::string(65, 'a')) == ValueId::Invalid);
    CHECK(value_name(ValueId::Invalid).empty());
    CHECK(value_by_name("flex") == ValueId::Flex);
    CHECK(value_by_name("-WEBKIT-BOX") == ValueId::WebkitBox);
    CHECK(value_name(value_by_name("rotatex")) == "rotateX");
    CHECK(value_by_name("-infinity") == ValueId::MinusInfinity && value_by_name("infinity") == ValueId::Infinity);
    ValueId internal = value_by_name("-internal-center");
    CHECK(internal != ValueId::Invalid);
    CHECK(!value_allowed_in_mode(internal, ParserMode::Standard) && value_allowed_in_mode(internal, ParserMode::UASheet));
    ValueId ring = value_by_name("-webkit-focus-ring-color");
    CHECK(!value_allowed_in_mode(ring, ParserMode::Standard) && value_allowed_in_mode(ring, ParserMode::Quirks) && value_allowed_in_mode(ring, ParserMode::UASheet));
    CHECK(value_allowed_in_mode(ValueId::Flex, ParserMode::Standard));
    std::printf("%d keywords, %d failures\n", kValueIdCount - 1, failures);
    return failures ? 1 : 0;
}
