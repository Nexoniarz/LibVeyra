import os,re,sys
root,out=sys.argv[1],sys.argv[2]; n=0; buf=[]
pat=re.compile(rb'<style[^>]*>(.*?)</style>',re.S|re.I)
for dp,_,fs in os.walk(root):
    for f in fs:
        if f.endswith(('.html','.htm','.xht','.xhtml','.svg')):
            for m in pat.finditer(open(os.path.join(dp,f),'rb').read()):
                p=os.path.join(out,'%d.css'%n); open(p,'wb').write(m.group(1)); n+=1
print(n)
