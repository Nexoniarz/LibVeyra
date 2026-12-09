#include "parser/rule.h"
#include <cstdio>
using namespace aperture::css;
int main(){ auto s=parse_stylesheet("p { content: 'a\n'; color: red); width: 1px }");
 for(auto&t:s->tokens()){std::string o; t.serialize(o); printf("[%d %d '%s'] ",(int)t.type,(int)t.block,o.c_str());} printf("\nrules %zu\n",s->rules.size());
 if(s->rules.size()) for(auto&d:s->rules[0]->declarations) printf("decl %.*s\n",(int)d.name.size(),d.name.data());}
