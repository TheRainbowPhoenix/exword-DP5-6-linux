import java.net.ServerSocket;
import java.net.Socket;
import java.net.InetAddress;
import java.io.InputStream;
import java.io.OutputStream;

public class EchoServer {
    public static void main(String[] args) throws Exception {
        ServerSocket server = new ServerSocket(9091, 1, InetAddress.getByName(args[0]));
        server.setSoTimeout(30000);
        System.out.println("SH4JC ECHO LISTEN 9091");
        Socket client = server.accept();
        server.close();
        client.setSoTimeout(15000);
        InputStream in = client.getInputStream();
        OutputStream out = client.getOutputStream();
        byte[] buf = new byte[256];
        int n;
        while ((n = in.read(buf)) > 0) {
            out.write(buf, 0, n);
            out.flush();
        }
        client.close();
        System.out.println("SH4JC ECHO PASS");
    }
}
