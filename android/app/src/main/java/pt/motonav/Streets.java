package pt.motonav;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Ruas a volta da rota, para a placa desenhar. Sem classes Android, para se poder testar no PC. */
final class Streets {
    static final int MAX_POINTS = 600; // igual a STREET_MAX_PTS em route_nav.h (MotoGPS)
    private static final double RADIUS = 600;

    static final class Way {
        final long id;
        final double[] lat, lon;
        final int width;

        Way(long id, double[] lat, double[] lon, int width) {
            this.id = id;
            this.lat = lat;
            this.lon = lon;
            this.width = width;
        }
    }

    private static final class Piece {
        List<double[]> pts;
        int width;
        double rank;
    }

    private final Map<Long, Way> ways = new HashMap<>();

    /** Largura no ecra da placa, por tipo de estrada. */
    static int width(String kind) {
        switch (kind) {
            case "motorway": case "trunk": return 13;
            case "primary": case "secondary": return 11;
            case "tertiary": return 9;
            case "unclassified": case "residential": case "living_street": return 7;
            default: return 0; // caminhos, ferrovias, acessos: nao se desenham
        }
    }

    static final int ZOOM = 14; // o mais detalhado que o servidor tem: cerca de 2 km de lado

    /** Quadrados de mapa {x, y} precisos para um troco da rota. */
    static Set<List<Integer>> tiles(RouteModel r, double from, double to) {
        Set<List<Integer>> out = new LinkedHashSet<>();
        double n = 1 << ZOOM;
        for (double s = from; ; s = Math.min(to, s + 150)) {
            double[] p = r.at(s);
            double x = MapCamera.worldX(p[1]) * n, y = MapCamera.worldY(p[0]) * n;
            double m = 400 / (40_075_017 * Math.cos(Math.toRadians(p[0])) / n); // 400 m para cada lado
            for (int i = (int) (y - m); i <= (int) (y + m); i++)
                for (int j = (int) (x - m); j <= (int) (x + m); j++) out.add(Arrays.asList(j, i));
            if (s >= to) return out;
        }
    }

    static List<Way> parse(byte[] tile, int tx, int ty) {
        List<Way> out = new ArrayList<>();
        double n = 1 << ZOOM;
        VectorTile.read(tile, "streets", "kind", (kind, x, y) -> {
            int w = width(kind);
            if (w == 0) return;
            double[] la = new double[x.length], lo = new double[x.length];
            for (int i = 0; i < x.length; i++) {
                lo[i] = MapCamera.lon((tx + x[i]) / n);
                la[i] = MapCamera.lat((ty + y[i]) / n);
            }
            out.add(new Way(((long) tx << 40) | ((long) ty << 20) | out.size(), la, lo, w));
        });
        return out;
    }

    /** Junta ruas novas e esquece as que ja ficaram longe. */
    void add(List<Way> l, double lat, double lon) {
        ways.values().removeIf(w -> {
            double[] v = RouteModel.local(w.lat[0], w.lon[0], lat, lon);
            return Math.hypot(v[0], v[1]) > 8_000;
        });
        for (Way w : l) if (w.lat.length > 1) ways.put(w.id, w);
    }

    /** Pontos {x, y, largura} perto de um sitio, primeiro as ruas mais proximas e maiores. Largura 0 = linha nova. */
    List<int[]> near(double lat, double lon, double oLa, double oLo) {
        double[] c = RouteModel.local(lat, lon, oLa, oLo);
        List<Piece> pieces = new ArrayList<>();
        for (Way w : ways.values()) {
            Piece p = null;
            double[] a = RouteModel.local(w.lat[0], w.lon[0], oLa, oLo);
            for (int i = 1; i < w.lat.length; i++) {
                double[] b = RouteModel.local(w.lat[i], w.lon[i], oLa, oLo);
                double d = distance(a, b, c);
                if (d > RADIUS) p = null;
                else {
                    if (p == null) {
                        p = new Piece();
                        p.pts = new ArrayList<>();
                        p.pts.add(a);
                        p.width = w.width;
                        p.rank = 1e9;
                        pieces.add(p);
                    }
                    p.pts.add(b);
                    p.rank = Math.min(p.rank, d - (w.width - 7) * 40);
                }
                a = b;
            }
        }
        pieces.sort((p, q) -> Double.compare(p.rank, q.rank));
        List<int[]> out = new ArrayList<>();
        for (Piece p : pieces) {
            List<double[]> s = RouteModel.simplify(p.pts, 3);
            if (out.size() + s.size() > MAX_POINTS) break;
            for (int i = 0; i < s.size(); i++)
                out.add(new int[] {(int) Math.round(s.get(i)[0]), (int) Math.round(s.get(i)[1]), i == 0 ? 0 : p.width});
        }
        return out;
    }

    private static double distance(double[] a, double[] b, double[] p) {
        double dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy;
        double t = l2 > 0 ? Math.max(0, Math.min(1, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l2)) : 0;
        return Math.hypot(a[0] + t * dx - p[0], a[1] + t * dy - p[1]);
    }
}
