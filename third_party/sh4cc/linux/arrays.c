#include <stdio.h>
#include <string.h>
int fib(int n) { if (n < 2) return n; return fib(n-1)+fib(n-2); }
int main(void)
{
    int a[5] = {5,2,4,1,3};
    int b[5];
    int i,j,t;
    memcpy(b,a,20);
    for(i=0;i<5;i++) for(j=i+1;j<5;j++) if(b[i]>b[j]) {
        t=b[i]; b[i]=b[j]; b[j]=t;
    }
    printf("C arrays %d%d%d%d%d fib=%d\n",b[0],b[1],b[2],b[3],b[4],fib(10));
    return b[0]!=1 || b[4]!=5 || fib(10)!=55;
}
