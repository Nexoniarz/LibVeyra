import sys
f,orig,i=sys.argv[1],sys.argv[2],int(sys.argv[3])
s=open(orig).read()
M=[
 ('        if (!seen_import_or_namespace) /* any number','        if (false) /* any number'),
 ('    if (block == Block::Page) /* @page shifts','    if (true) /* @page shifts'),
 ('            important = true;\n','            important = false;\n'),
 ('            if (block == Block::Keyframe || block == Block::PositionTry || descriptor) {','            if (false) {'),
 ('    if (custom_property_ambiguity) {','    if (false) {'),
 ('    while (i + 1 < end && t()[i].is_delim(\'.\') && t()[i + 1].type == TokenType::Ident) {','    while (i < end && t()[i].is_delim(\'.\')) { if (i + 1 >= end || t()[i + 1].type != TokenType::Ident) { i++; break; }'),
]
o,n=M[i]; assert s.count(o)==1,(i,o); open(f,'w').write(s.replace(o,n))
