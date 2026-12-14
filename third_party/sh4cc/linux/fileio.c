#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
int main(void)
{
    char buf[16];
    int fd = open("/tmp/c-file-test", O_RDWR|O_CREAT|O_TRUNC, 0600);
    if(fd<0) return 1;
    if(write(fd,"linux",5)!=5 || lseek(fd,0,SEEK_SET)!=0) return 2;
    memset(buf,0,16);
    if(read(fd,buf,5)!=5 || close(fd)!=0 || unlink("/tmp/c-file-test")!=0) return 3;
    if(strcmp(buf,"linux")!=0) return 4;
    printf("C file %s bytes=%u\n",buf,strlen(buf));
    return 0;
}
