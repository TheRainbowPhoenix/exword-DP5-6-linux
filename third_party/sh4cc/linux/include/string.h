#ifndef SH4CC_STRING_H
#define SH4CC_STRING_H
unsigned int strlen(const char *s);
int strcmp(const char *a,const char *b);
void *memcpy(void *dest,const void *src,unsigned int n);
void *memset(void *dest,int value,unsigned int n);
#endif
