/* SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <string.h>
int catwm_main(int,char **);
int cterm_main(int,char **);
int xprobe_main(void);
int main(int argc,char **argv)
{
    const char *name=strrchr(argv[0],'/');name=name?name+1:argv[0];
    if(!strcmp(name,"catwm"))return catwm_main(argc,argv);
    if(!strcmp(name,"cterm"))return cterm_main(argc,argv);
    if(!strcmp(name,"xprobe"))return xprobe_main();
    fputs("invoke as catwm, cterm or xprobe\n",stderr);
    return 2;
}
