package pt.motonav;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/** Le as linhas de uma camada de um mapa vetorial (formato MVT). Sem classes Android, para se poder testar no PC. */
final class VectorTile {
    interface Lines { void line(String kind, double[] x, double[] y); } // x, y: 0 a 1 dentro do quadrado

    /** Um bloco protobuf: avanca campo a campo. */
    private static final class Buf {
        final byte[] b;
        int p, end, field, wire;

        Buf(byte[] b, int p, int end) {
            if (p < 0 || end < p || end > b.length) throw new IllegalStateException("Mapa de ruas estragado.");
            this.b = b;
            this.p = p;
            this.end = end;
        }

        long varint() {
            long r = 0;
            for (int s = 0; s < 64; s += 7) {
                if (p >= end) break;
                byte c = b[p++];
                r |= (long) (c & 0x7F) << s;
                if (c >= 0) return r;
            }
            throw new IllegalStateException("Mapa de ruas estragado.");
        }

        boolean next() {
            if (p >= end) return false;
            long k = varint();
            field = (int) (k >> 3);
            wire = (int) (k & 7);
            return true;
        }

        Buf sub() {
            int n = (int) varint();
            Buf r = new Buf(b, p, p + n);
            p += n;
            return r;
        }

        String text() {
            Buf s = sub();
            return new String(b, s.p, s.end - s.p, StandardCharsets.UTF_8);
        }

        void skip() {
            if (wire == 0) varint();
            else if (wire == 1) p += 8;
            else if (wire == 2) sub();
            else if (wire == 5) p += 4;
            else throw new IllegalStateException("Mapa de ruas estragado.");
        }
    }

    private VectorTile() {}

    static void read(byte[] data, String layer, String key, Lines out) {
        Buf t = new Buf(data, 0, data.length);
        while (t.next()) if (t.field == 3 && t.wire == 2) layer(t.sub(), layer, key, out); else t.skip();
    }

    private static void layer(Buf l, String want, String key, Lines out) {
        String name = "";
        List<String> keys = new ArrayList<>(), values = new ArrayList<>();
        List<Buf> features = new ArrayList<>();
        double extent = 4096;
        while (l.next()) {
            if (l.field == 1) name = l.text();
            else if (l.field == 2) features.add(l.sub());
            else if (l.field == 3) keys.add(l.text());
            else if (l.field == 4) {
                Buf v = l.sub();
                String s = ""; // so interessam os textos
                while (v.next()) if (v.field == 1) s = v.text(); else v.skip();
                values.add(s);
            } else if (l.field == 5) extent = l.varint();
            else l.skip();
        }
        if (!name.equals(want)) return;
        int k = keys.indexOf(key);
        for (Buf f : features) {
            String kind = "";
            Buf geometry = null;
            long type = 0;
            while (f.next()) {
                if (f.field == 2) {
                    Buf g = f.sub();
                    while (g.p < g.end) {
                        long a = g.varint(), b = g.varint();
                        if (a == k && b < values.size()) kind = values.get((int) b);
                    }
                } else if (f.field == 3) type = f.varint();
                else if (f.field == 4) geometry = f.sub();
                else f.skip();
            }
            if (type == 2 && geometry != null) lines(geometry, kind, extent, out);
        }
    }

    private static void lines(Buf g, String kind, double extent, Lines out) {
        long x = 0, y = 0;
        List<double[]> pts = new ArrayList<>();
        while (g.p < g.end) {
            long c = g.varint();
            int cmd = (int) (c & 7);
            if (cmd != 1 && cmd != 2) continue; // fechar poligono: nao acontece em linhas
            for (long n = c >> 3; n > 0; n--) {
                if (cmd == 1) { emit(pts, kind, out); pts = new ArrayList<>(); }
                x += zigzag(g.varint());
                y += zigzag(g.varint());
                pts.add(new double[] {x / extent, y / extent});
            }
        }
        emit(pts, kind, out);
    }

    private static long zigzag(long v) { return (v >>> 1) ^ -(v & 1); }

    private static void emit(List<double[]> pts, String kind, Lines out) {
        if (pts.size() < 2) return;
        double[] x = new double[pts.size()], y = new double[x.length];
        for (int i = 0; i < x.length; i++) { x[i] = pts.get(i)[0]; y[i] = pts.get(i)[1]; }
        out.line(kind, x, y);
    }
}
