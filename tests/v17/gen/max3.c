#include <stdio.h>
int main(void){long a,b,c;if(scanf("%ld %ld %ld",&a,&b,&c)!=3)return 2;long m=a>b?a:b;if(c>m)m=c;printf("%ld\n",m);return 0;}
