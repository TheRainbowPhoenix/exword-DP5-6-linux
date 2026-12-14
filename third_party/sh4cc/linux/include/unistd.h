#ifndef SH4CC_UNISTD_H
#define SH4CC_UNISTD_H
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
int read(int fd,void *buf,int n);
int write(int fd,const void *buf,int n);
int close(int fd);
int unlink(const char *path);
int lseek(int fd,int offset,int whence);
#endif
