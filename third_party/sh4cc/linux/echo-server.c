#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>

/* Single connection, binary-safe TCP echo over the private USB interface. */
int main(void)
{
    struct sockaddr_in addr;
    char buf[256];
    int server, client, n, done, k;
    if (sizeof(addr) != 16) return 1;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(9090);
    addr.sin_addr.s_addr = htonl(0xc0a84d02u);
    server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) return 2;
    if (bind(server, &addr, sizeof(addr)) < 0 || listen(server, 1) < 0) {
        close(server);
        return 3;
    }
    puts("SH4CC ECHO LISTEN 9090");
    client = accept(server, 0, 0);
    close(server);
    if (client < 0) return 4;
    while ((n = read(client, buf, sizeof(buf))) > 0) {
        done = 0;
        while (done < n) {
            k = write(client, buf + done, n - done);
            if (k <= 0) { close(client); return 5; }
            done += k;
        }
    }
    close(client);
    if (n < 0) return 6;
    puts("SH4CC ECHO PASS");
    return 0;
}
