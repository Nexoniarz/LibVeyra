#include "parser/rule.h"
#include <cstdio>
int main(int c,char**v){ std::string s; int n=atoi(v[1]); for(int i=0;i<n;i++) s+=v[2]; auto sh=aperture::css::parse_stylesheet(s); printf("ok %zu\n",sh->rules.size()); }
