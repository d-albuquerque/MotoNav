package pt.motonav;

import java.util.ArrayList;
import java.util.List;

/** Contas do mapa (Web Mercator). Sem classes Android, para se poder testar no PC. */
final class MapCamera {
    static final int MIN_ZOOM = 3, MAX_ZOOM = 19;

    static final class Tile {
        int z, x, y;
        long key() { return key(z, x, y); }
        static long key(int z, int x, int y) { return ((long) z << 48) | ((long) x << 24) | y; }
    }

    double x = 0.5, y = 0.5, zoom = 13; // centro no mundo (0 a 1) e zoom continuo
    double tilePx = 512;                // tamanho de um quadrado do mapa no ecra, com zoom inteiro
    int w = 1, h = 1;

    static double worldX(double lon) { return (lon + 180) / 360; }

    static double worldY(double lat) {
        double r = Math.toRadians(Math.max(-85, Math.min(85, lat)));
        return (1 - Math.log(Math.tan(r) + 1 / Math.cos(r)) / Math.PI) / 2;
    }

    static double lon(double worldX) { return worldX * 360 - 180; }
    static double lat(double worldY) { return Math.toDegrees(Math.atan(Math.sinh(Math.PI * (1 - 2 * worldY)))); }

    /** Pixels que o mundo inteiro ocupa. */
    double size() { return tilePx * Math.pow(2, zoom); }

    double sx(double wx) { return w / 2.0 + (wx - x) * size(); }
    double sy(double wy) { return h / 2.0 + (wy - y) * size(); }

    void zoomTo(double z) { zoom = Math.max(MIN_ZOOM, Math.min(MAX_ZOOM, z)); }

    void pan(double dx, double dy) {
        x = Math.max(0, Math.min(1, x + dx / size()));
        y = Math.max(0, Math.min(1, y + dy / size()));
    }

    /** Muda o zoom sem mexer no ponto do mapa debaixo dos dedos. */
    void zoomAt(double factor, double px, double py) {
        double wx = x + (px - w / 2.0) / size(), wy = y + (py - h / 2.0) / size();
        zoomTo(zoom + Math.log(factor) / Math.log(2));
        x = wx - (px - w / 2.0) / size();
        y = wy - (py - h / 2.0) / size();
    }

    /** Mostra a area toda, com uma margem. */
    void fit(double x0, double y0, double x1, double y1) {
        x = (x0 + x1) / 2;
        y = (y0 + y1) / 2;
        double s = Math.min(w * 0.82 / Math.max(1e-9, x1 - x0), h * 0.82 / Math.max(1e-9, y1 - y0));
        zoomTo(Math.min(16, Math.log(s / tilePx) / Math.log(2)));
    }

    /** Quadrados do mapa visiveis, do centro para fora. */
    List<Tile> visible() {
        int z = Math.max(MIN_ZOOM, Math.min(MAX_ZOOM, (int) Math.round(zoom))), n = 1 << z;
        double hw = w / 2.0 / size(), hh = h / 2.0 / size();
        int x0 = Math.max(0, (int) Math.floor((x - hw) * n)), x1 = Math.min(n - 1, (int) Math.floor((x + hw) * n));
        int y0 = Math.max(0, (int) Math.floor((y - hh) * n)), y1 = Math.min(n - 1, (int) Math.floor((y + hh) * n));
        List<Tile> out = new ArrayList<>();
        for (int ty = y0; ty <= y1; ty++) for (int tx = x0; tx <= x1; tx++) {
            Tile t = new Tile();
            t.z = z;
            t.x = tx;
            t.y = ty;
            out.add(t);
        }
        final double cx = x * n - 0.5, cy = y * n - 0.5;
        out.sort((a, b) -> Double.compare(Math.hypot(a.x - cx, a.y - cy), Math.hypot(b.x - cx, b.y - cy)));
        return out;
    }
}
