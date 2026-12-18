#!/usr/bin/env python3
"""v0.16a 依存链接解析：link-parser -links=1 输出 -> (left_word, link, right_word)。
LEFT-WALL/RIGHT-WALL 等虚拟词保留但标记。"""
import re,subprocess,sys
def parse_links(text,timeout=15):
 text=text.replace('\n',' ').replace('!','.').replace(';','.').strip()
 if not text: return None
 try:
  p=subprocess.run(['link-parser','-graphics=0','-links=1','-limit=1'],input=text+'\n',capture_output=True,text=True,timeout=timeout)
 except Exception: return None
 out=p.stdout; idx=out.find('Found ')
 if idx<0: return None
 lines=out[idx:].splitlines()
 links=[]; words=[]
 started=False
 for ln in lines:
  if ln.startswith('Found '): continue
  if ln.startswith(' '):
   # 词行： " (m)   left  label  ----label---  label  right" 或首行 "       LEFT-WALL ..."
   toks=ln.split()
   if len(toks)>=4 and '----' in ln:
    # 列： (m) left left-label ----right-label--- right-label right
    link=next((t for t in toks if '----' in t),'')
    li=toks.index(link)
    left=toks[li-2] if li>=2 else toks[0]
    right=toks[-1]
    links.append((left,link.strip('-'),right))
   elif len(toks)>=3 and ('LEFT-WALL' in ln or 'RIGHT-WALL' in ln):
    # 首/尾行
    link=next((t for t in toks if '----' in t),'')
    if link:
     li=toks.index(link); left=toks[li-1]; right=toks[-1]
     links.append((left,link.strip('-'),right))
   else:
    words.append(ln.strip())
  elif ln.startswith('Bye'): break
 return links
def strip_pos(w):
 w=re.sub(r'\[!\]','',w)
 w=re.sub(r'[{}!]','',w)
 # 词性后缀：如 costs.v / glass.n-u；数字小数如 1.2 保留
 if re.fullmatch(r'\d[\d,]*(?:\.\d+)?',w): return w
 return re.split(r'[.\\]',w)[0]
if __name__=='__main__':
 ls=parse_links('One glass costs $5, but every second glass costs only 60% of the price.')
 for l in (ls or [])[:12]: print(l)
