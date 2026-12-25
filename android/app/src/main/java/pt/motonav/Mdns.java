package pt.motonav;

import android.util.Log;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.net.DatagramPacket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.MulticastSocket;
import java.net.NetworkInterface;
import java.nio.charset.StandardCharsets;
import java.util.Collections;

/** Responde na rede local a quem procura "motonav.local". So trata desse nome. */
final class Mdns {
    static final String NAME = "motonav.local";
    private static final int PORT = 5353, A = 1, AAAA = 28, ANY = 255;

    private final NetworkInterface net;
    private final MulticastSocket socket;
    private final InetAddress group;

    Mdns(NetworkInterface n) throws IOException {
        net = n;
        group = InetAddress.getByName("224.0.0.251");
        socket = new MulticastSocket(null);
        try {
            socket.setReuseAddress(true); // o Android tambem usa esta porta
            socket.bind(new InetSocketAddress(PORT));
            socket.setNetworkInterface(n);
            socket.setTimeToLive(255);
            socket.joinGroup(new InetSocketAddress(group, PORT), n);
        } catch (IOException | RuntimeException e) {
            socket.close();
            throw e;
        }
        Thread t = new Thread(this::run, "mdns");
        t.setDaemon(true);
        t.start();
    }

    void close() { socket.close(); }

    private void run() {
        byte[] b = new byte[1500];
        try {
            byte[] hello = answer(0, ANY); // anuncia o endereco novo
            if (hello != null) socket.send(to(hello, group, PORT));
        } catch (IOException e) { Log.w("MotoNav", e); }
        while (!socket.isClosed()) {
            DatagramPacket p = new DatagramPacket(b, b.length);
            try {
                socket.receive(p);
                int type = asks(b, p.getLength());
                if (type == 0) continue;
                // uma pergunta de uma porta normal espera a resposta so para si
                boolean direct = p.getPort() != PORT;
                byte[] r = answer(direct ? (b[0] & 0xFF) << 8 | b[1] & 0xFF : 0, type);
                if (r != null) socket.send(direct ? to(r, p.getAddress(), p.getPort()) : to(r, group, PORT));
            } catch (IOException e) {
                if (!socket.isClosed()) {
                    Log.w("MotoNav", e);
                    try { Thread.sleep(1000); } catch (InterruptedException x) { return; }
                }
            }
        }
    }

    private static DatagramPacket to(byte[] d, InetAddress a, int port) { return new DatagramPacket(d, d.length, a, port); }

    /** Que tipo de endereco pedem para o nosso nome; 0 = a pergunta nao e connosco. */
    static int asks(byte[] b, int len) {
        if (len < 12 || (b[2] & 0x80) != 0) return 0; // e uma resposta de outro aparelho
        int count = (b[4] & 0xFF) << 8 | b[5] & 0xFF, p = 12, found = 0;
        for (int q = 0; q < count; q++) {
            StringBuilder name = new StringBuilder();
            int at = p, jumps = 0;
            boolean jumped = false;
            while (true) {
                if (at >= len) return found;
                int n = b[at] & 0xFF;
                if (n == 0) { if (!jumped) p = at + 1; break; }
                if (n >= 0xC0) { // o resto do nome esta noutro sitio do pacote
                    if (at + 1 >= len || ++jumps > 10) return found;
                    if (!jumped) p = at + 2;
                    jumped = true;
                    at = (n & 0x3F) << 8 | b[at + 1] & 0xFF;
                    continue;
                }
                if (at + 1 + n > len) return found;
                if (name.length() > 0) name.append('.');
                name.append(new String(b, at + 1, n, StandardCharsets.UTF_8));
                at += n + 1;
            }
            if (p + 4 > len) return found;
            int type = (b[p] & 0xFF) << 8 | b[p + 1] & 0xFF;
            p += 4;
            if (!name.toString().equalsIgnoreCase(NAME) || (type != A && type != AAAA && type != ANY)) continue;
            found = found == 0 || found == type ? type : ANY;
        }
        return found;
    }

    private byte[] answer(int id, int type) {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        int n = 0;
        for (InetAddress a : Collections.list(net.getInetAddresses())) {
            int t = a instanceof Inet4Address ? A : AAAA;
            if (type != ANY && type != t) continue;
            for (String s : NAME.split("\\.")) { o.write(s.length()); o.write(s.getBytes(StandardCharsets.UTF_8), 0, s.length()); }
            byte[] ip = a.getAddress();
            byte[] rest = {0, 0, (byte) t, (byte) 0x80, 1, 0, 0, 0, 120, 0, (byte) ip.length}; // valido durante 120 s
            o.write(rest, 0, rest.length);
            o.write(ip, 0, ip.length);
            n++;
        }
        if (n == 0) return null;
        byte[] body = o.toByteArray(), r = new byte[12 + body.length];
        r[0] = (byte) (id >> 8);
        r[1] = (byte) id;
        r[2] = (byte) 0x84;
        r[7] = (byte) n;
        System.arraycopy(body, 0, r, 12, body.length);
        return r;
    }
}
