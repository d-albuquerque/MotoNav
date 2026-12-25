package pt.motonav;

import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/** Protocolo com a placa. Tem de ser igual a route_nav.cpp e phone_packets.cpp (MotoGPS). */
final class Packets {
    static final int STATE = 1, STREET = 2, ROUTE = 3, STREETS = 6, ALERT = 4, MEDIA = 5, HELLO = 7, COVER = 8, PHOTO = 9, FAVORITES = 11, NOTICE = 12, REMOTE = 13, WIFI = 14, LEAN = 15, SPEED = 16;
    static final int CALL = 1, MISSED = 2, MESSAGE = 3;

    private Packets() {}

    private static int lim(double v, int lo, int hi) {
        if (Double.isNaN(v)) return 0;
        return (int) Math.max(lo, Math.min(hi, Math.round(v)));
    }

    private static void w16(ByteArrayOutputStream o, int v) {
        o.write(v & 0xFF);
        o.write((v >> 8) & 0xFF);
    }

    private static void w32(ByteArrayOutputStream o, int v) {
        w16(o, v);
        w16(o, v >> 16);
    }

    static byte[] state(NavState s) {
        ByteArrayOutputStream o = new ByteArrayOutputStream(37);
        o.write(STATE);
        o.write((s.active ? 1 : 0) | (s.rerouting ? 2 : 0) | (s.arrived ? 4 : 0) | (s.onRoute ? 8 : 0) | (s.noGps ? 16 : 0));
        o.write(s.kind);
        o.write(lim(s.exit, 0, 20));
        w16(o, lim(s.angle, -180, 180));
        w32(o, lim(s.distance, 0, 9_999_999));
        w32(o, 0);
        w32(o, lim(s.remaining, 0, 9_999_999));
        w32(o, lim(s.remainingTime, 0, 999_999));
        w16(o, lim(s.progress * 1000, 0, 1000));
        w16(o, lim(s.speedKmh * 10, 0, 4000));
        w16(o, s.etaMinutes < 0 ? 0xFFFF : s.etaMinutes);
        w16(o, lim(s.heading * 10, 0, 3600));
        o.write(s.routeId);
        w16(o, lim(s.x, -32000, 32000));
        w16(o, lim(s.y, -32000, 32000));
        o.write(lim(s.limit, 0, 255));
        o.write(s.frame);
        return o.toByteArray();
    }

    /** Corta sem partir letras a meio. */
    static byte[] utf8(String s, int max) {
        String t = s == null ? "" : s.replace('\0', ' ');
        if (t.length() > max) t = t.substring(0, max);
        byte[] b = t.getBytes(StandardCharsets.UTF_8);
        while (b.length > max) {
            t = t.substring(0, t.offsetByCodePoints(t.length(), -1));
            b = t.getBytes(StandardCharsets.UTF_8);
        }
        return b;
    }

    static byte[] street(String text) {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        o.write(STREET);
        byte[] b = utf8(text, 120);
        o.write(b, 0, b.length);
        return o.toByteArray();
    }

    static List<byte[]> route(int id, List<double[]> pts) {
        final int per = 40;
        int parts = Math.max(1, (pts.size() + per - 1) / per);
        List<byte[]> out = new ArrayList<>();
        for (int p = 0; p < parts; p++) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            o.write(ROUTE);
            o.write(id);
            o.write(p);
            o.write(parts);
            for (int i = p * per; i < Math.min(pts.size(), (p + 1) * per); i++) {
                w16(o, lim(pts.get(i)[0], -32000, 32000));
                w16(o, lim(pts.get(i)[1], -32000, 32000));
            }
            out.add(o.toByteArray());
        }
        return out;
    }

    /** Ruas a volta: pontos {x, y, largura}. Uma lista vazia apaga as que la estao. */
    static List<byte[]> streets(int frame, int id, List<int[]> pts) {
        final int per = 47;
        int parts = Math.max(1, (pts.size() + per - 1) / per);
        List<byte[]> out = new ArrayList<>();
        for (int p = 0; p < parts; p++) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            o.write(STREETS);
            o.write(frame);
            o.write(id);
            o.write(p);
            o.write(parts);
            for (int[] q : pts.subList(p * per, Math.min(pts.size(), (p + 1) * per))) {
                w16(o, lim(q[0], -32000, 32000));
                w16(o, lim(q[1], -32000, 32000));
                o.write(q[2]);
            }
            out.add(o.toByteArray());
        }
        return out;
    }

    /** Imagem ja comprimida: COVER (capa) ou PHOTO (contacto). null = sem imagem. */
    static List<byte[]> image(int type, int id, byte[] data) {
        final int per = 240;
        int parts = data == null ? 0 : (data.length + per - 1) / per;
        List<byte[]> out = new ArrayList<>();
        if (parts == 0) out.add(new byte[] {(byte) type, (byte) id, 0, 0});
        for (int p = 0; p < parts; p++) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            o.write(type);
            o.write(id);
            o.write(p);
            o.write(parts);
            o.write(data, p * per, Math.min(per, data.length - p * per));
            out.add(o.toByteArray());
        }
        return out;
    }

    /** kind 0 = a chamada terminou. */
    static byte[] alert(int kind, boolean accept, boolean decline, String app, String title, String text) {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        o.write(ALERT);
        o.write(kind);
        o.write((accept ? 1 : 0) | (decline ? 2 : 0));
        texts(o, utf8(app, 22), utf8(title, 60), utf8(text, 150));
        return o.toByteArray();
    }

    static byte[] media(boolean available, boolean playing, int volume, double duration, double elapsed,
                        String player, String title, String artist) {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        o.write(MEDIA);
        o.write((available ? 1 : 0) | (playing ? 2 : 0));
        o.write(volume < 0 ? 255 : Math.min(100, volume));
        w32(o, lim(duration * 10, 0, Integer.MAX_VALUE));
        w32(o, lim(elapsed * 10, 0, Integer.MAX_VALUE));
        texts(o, utf8(player, 22), utf8(title, 62), utf8(artist, 62));
        return o.toByteArray();
    }

    private static void texts(ByteArrayOutputStream o, byte[]... parts) {
        for (byte[] b : parts) {
            o.write(b, 0, b.length);
            o.write(0);
        }
    }

    /** Que favoritos tem morada definida, para o menu da placa. */
    static byte[] favorites(boolean home, boolean work) {
        return new byte[] {FAVORITES, (byte) ((home ? 1 : 0) | (work ? 2 : 0))};
    }

    /** Aviso curto que aparece durante alguns segundos na placa. */
    static byte[] notice(String text) {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        o.write(NOTICE);
        texts(o, utf8(text, 90));
        return o.toByteArray();
    }

    /** Pagina de controlo: 0 = desligada, 1 = sem Wi-Fi, 2 = pronta (com codigo QR, endereco e codigo). */
    static byte[] remote(int state, byte[] qr, String address, String code) {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        o.write(REMOTE);
        o.write(state);
        if (qr != null) {
            o.write(Qr.SIZE);
            o.write(qr, 0, qr.length);
            texts(o, utf8(address, 30), utf8(code, 8));
        }
        return o.toByteArray();
    }

    /** Se o telemovel esta ligado a uma rede Wi-Fi. */
    static byte[] wifi(boolean on) { return new byte[] {WIFI, (byte) (on ? 1 : 0)}; }

    /** Inclinacao em graus, positiva para a direita. A placa mostra-a durante 2 segundos. */
    static byte[] lean(int degrees) { return new byte[] {LEAN, (byte) degrees}; }

    /** Velocidade sem rota (com rota vai no estado); negativa = parada. */
    static byte[] speed(int kmh) { return new byte[] {SPEED, (byte) (kmh < 0 ? 255 : Math.min(254, kmh))}; }

    static byte[] hello(int h, int m, int s) {
        return new byte[] {HELLO, 1, (byte) h, (byte) m, (byte) s};
    }
}
