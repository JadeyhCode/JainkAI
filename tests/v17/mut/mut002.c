#include <stdio.h>=
int main(void){long n;if(scanf("%ld",&n)!=1)return 2;long s=0;for(long i=1;i<=n;i++)s+=i;printf("%ld\n",s);return 0;}
