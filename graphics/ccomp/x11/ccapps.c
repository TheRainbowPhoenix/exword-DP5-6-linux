/* SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>
int catwm_main(int,char **);
int st_main(int,char **);
int xprobe_main(void);
int dp5_launcher_main(void);
int main(int argc,char **argv)
{
    const char *name=strrchr(argv[0],'/');name=name?name+1:argv[0];
    if(!strcmp(name,"catwm"))return catwm_main(argc,argv);
    if(!strcmp(name,"st"))return st_main(argc,argv);
    if(!strcmp(name,"xprobe"))return xprobe_main();
    if(!strcmp(name,"dp5-launcher"))return dp5_launcher_main();
    fputs("invoke as catwm, st, xprobe or dp5-launcher\n",stderr);
    return 2;
}
