#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv)
{
    int n;
    if(argc!=3 || strcmp(argv[1],"exword")!=0) return 1;
    n=atoi(argv[2]);
    printf("C args %s %d hex=%x\n",argv[1],n,n);
    return n!=42;
}
