#!/usr/bin/env python3
"""v0.16c（原 v0.17b） 模板生成基线：只生成小 C 程序，隐藏测试由 v17lab 执行。"""
import argparse, os, sys

T = {
    "sum_n": '#include <stdio.h>\nint main(void){long n;if(scanf("%ld",&n)!=1)return 2;long s=0;for(long i=1;i<=n;i++)s+=i;printf("%ld\\n",s);return 0;}\n',
    "double_n": '#include <stdio.h>\nint main(void){long n;if(scanf("%ld",&n)!=1)return 2;printf("%ld\\n",n*2);return 0;}\n',
    "fahrenheit": '#include <stdio.h>\nint main(void){double f;if(scanf("%lf",&f)!=1)return 2;printf("%.2f\\n",(f-32)*5.0/9.0);return 0;}\n',
    "max3": '#include <stdio.h>\nint main(void){long a,b,c;if(scanf("%ld %ld %ld",&a,&b,&c)!=3)return 2;long m=a>b?a:b;if(c>m)m=c;printf("%ld\\n",m);return 0;}\n',
}
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--spec", required=True, choices=sorted(T))
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "w", encoding="utf-8") as f: f.write(T[a.spec])
    print(a.out)
    return 0
if __name__ == "__main__":
    sys.exit(main())
