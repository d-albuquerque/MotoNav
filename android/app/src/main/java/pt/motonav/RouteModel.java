package pt.motonav;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;

/** Uma rota pronta a seguir: linha, distancias acumuladas e manobras. Sem classes Android. */
final class RouteModel {
    static final double M_PER_DEG = 111_195.0;

    static final class Maneuver {
        double s, end, angle, angleIn; // end: onde se sai da rotunda; nas outras manobras e igual a s
        int kind, exit;
        String label;
    }

    static final class Match {
        double s, distance, lat, lon;
    }

    final double[] lat, lon, cum;
    final double travelTime;
    final List<Maneuver> maneuvers = new ArrayList<>();
    private final int[] limit;    // km/h em cada segmento, 0 = desconhecido
    double limitsTo;              // ate onde ja foram pedidos os limites
    String costing = "motorcycle"; // perfil usado para calcular a rota

    RouteModel(double[] lat, double[] lon, double travelTime) {
        this.lat = lat;
        this.lon = lon;
        this.travelTime = travelTime;
        cum = new double[lat.length];
        limit = new int[lat.length];
        for (int i = 1; i < lat.length; i++) {
            double[] v = local(lat[i], lon[i], lat[i - 1], lon[i - 1]);
            cum[i] = cum[i - 1] + Math.hypot(v[0], v[1]);
        }
    }

    double total() { return cum[cum.length - 1]; }

    int limitAt(double s) {
        int i = java.util.Arrays.binarySearch(cum, s);
        if (i < 0) i = -i - 2;
        return limit[Math.max(0, Math.min(limit.length - 1, i))];
    }

    /** Aplica um limite aos segmentos cujo meio fica entre a e b. */
    void setLimit(double a, double b, int kmh) {
        for (int i = 0; i + 1 < cum.length; i++) {
            double mid = (cum[i] + cum[i + 1]) / 2;
            if (mid >= a && mid <= b) limit[i] = kmh;
        }
    }

    /** A manobra a mostrar em s. Uma rotunda fica ate a mota sair dela. */
    Maneuver next(double s) {
        int n = maneuvers.size();
        for (int i = 0; i < n; i++) {
            Maneuver m = maneuvers.get(i);
            double until = m.s - 2;
            if (m.end > m.s) {
                until = m.end + 8; // margem para o erro do GPS
                if (i + 1 < n) until = Math.max(m.end, Math.min(until, maneuvers.get(i + 1).s - 10));
            }
            if (s < until) return m;
        }
        return maneuvers.get(n - 1);
    }

    /** Metros (este, norte) em relacao a uma origem proxima. */
    static double[] local(double la, double lo, double oLa, double oLo) {
        return new double[] {(lo - oLo) * M_PER_DEG * Math.cos(Math.toRadians(oLa)), (la - oLa) * M_PER_DEG};
    }

    static double turn(double from, double to) {
        double d = (to - from) % 360;
        if (d > 180) d -= 360;
        if (d < -180) d += 360;
        return d;
    }

    double[] at(double s) {
        int n = cum.length;
        if (s <= 0) return new double[] {lat[0], lon[0]};
        if (s >= total()) return new double[] {lat[n - 1], lon[n - 1]};
        int lo = 0, hi = n - 1;
        while (hi - lo > 1) {
            int mid = (lo + hi) / 2;
            if (cum[mid] <= s) lo = mid; else hi = mid;
        }
        double t = (s - cum[lo]) / Math.max(cum[hi] - cum[lo], 0.001);
        return new double[] {lat[lo] + (lat[hi] - lat[lo]) * t, lon[lo] + (lon[hi] - lon[lo]) * t};
    }

    /** Rumo da rota a volta de s (0 = norte). */
    double bearing(double s) {
        double a = Math.max(0, Math.min(s, total() - 12)), b = Math.min(total(), a + 12);
        double[] p = at(a), q = at(b), v = local(q[0], q[1], p[0], p[1]);
        return (Math.toDegrees(Math.atan2(v[0], v[1])) + 360) % 360;
    }

    /** Ponto da rota mais proximo, so entre as distancias indicadas. */
    Match match(double la, double lo, double s0, double s1) { return match(la, lo, s0, s1, -1, -1); }

    /**
     * Com course >= 0, evita os trocos em sentido contrario: a estrada por onde se entra
     * numa rotunda e a por onde se sai podem estar a poucos metros uma da outra.
     * Com expected >= 0, desconfia de saltos para longe dessa distancia.
     */
    Match match(double la, double lo, double s0, double s1, double course, double expected) {
        Match best = null;
        double bestScore = 0;
        for (int i = 0; i + 1 < lat.length; i++) {
            if (cum[i + 1] < s0 || cum[i] > s1) continue;
            double[] a = local(lat[i], lon[i], la, lo), b = local(lat[i + 1], lon[i + 1], la, lo);
            double dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy;
            double t = l2 > 0 ? Math.max(0, Math.min(1, -(a[0] * dx + a[1] * dy) / l2)) : 0;
            double d = Math.hypot(a[0] + t * dx, a[1] + t * dy);
            double score = d;
            if (course >= 0 && Math.abs(turn(course, Math.toDegrees(Math.atan2(dx, dy)))) > 110) score += 25;
            if (expected >= 0) score += 0.15 * Math.max(0, Math.abs(cum[i] + t * (cum[i + 1] - cum[i]) - expected) - 15);
            if (best == null || score < bestScore) {
                bestScore = score;
                if (best == null) best = new Match();
                best.distance = d;
                best.s = cum[i] + t * (cum[i + 1] - cum[i]);
                best.lat = lat[i] + t * (lat[i + 1] - lat[i]);
                best.lon = lon[i] + t * (lon[i + 1] - lon[i]);
            }
        }
        return best;
    }

    /** Troco da rota em metros, simplificado para caber na placa. */
    List<double[]> window(double s0, double s1, double oLa, double oLo, int maxPoints) {
        double a = Math.max(0, s0), b = Math.min(total(), s1);
        List<double[]> pts = new ArrayList<>();
        double[] p = at(a);
        pts.add(local(p[0], p[1], oLa, oLo));
        for (int i = 0; i < lat.length; i++)
            if (cum[i] > a && cum[i] < b) pts.add(local(lat[i], lon[i], oLa, oLo));
        p = at(b);
        pts.add(local(p[0], p[1], oLa, oLo));
        double tol = 1;
        List<double[]> out = simplify(pts, tol);
        while (out.size() > maxPoints) out = simplify(pts, tol *= 1.6);
        return out;
    }

    /** Douglas-Peucker sem recursao. */
    static List<double[]> simplify(List<double[]> p, double tol) {
        int n = p.size();
        if (n < 3) return p;
        boolean[] keep = new boolean[n];
        keep[0] = keep[n - 1] = true;
        ArrayDeque<int[]> stack = new ArrayDeque<>();
        stack.push(new int[] {0, n - 1});
        while (!stack.isEmpty()) {
            int[] r = stack.pop();
            double[] a = p.get(r[0]), b = p.get(r[1]);
            double dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy, worst = 0;
            int k = -1;
            for (int m = r[0] + 1; m < r[1]; m++) {
                double ex = p.get(m)[0] - a[0], ey = p.get(m)[1] - a[1];
                double t = l2 > 0 ? Math.max(0, Math.min(1, (ex * dx + ey * dy) / l2)) : 0;
                double d = Math.hypot(ex - t * dx, ey - t * dy);
                if (d > worst) { worst = d; k = m; }
            }
            if (k >= 0 && worst > tol) {
                keep[k] = true;
                stack.push(new int[] {r[0], k});
                stack.push(new int[] {k, r[1]});
            }
        }
        List<double[]> out = new ArrayList<>();
        for (int i = 0; i < n; i++) if (keep[i]) out.add(p.get(i));
        return out;
    }

    /** O contrario de decode(), para os pontos de i0 a i1. */
    String encode(int i0, int i1) {
        StringBuilder b = new StringBuilder();
        long a = 0, o = 0;
        for (int i = i0; i <= i1; i++) {
            long x = Math.round(lat[i] * 1e6), y = Math.round(lon[i] * 1e6);
            varint(b, x - a);
            varint(b, y - o);
            a = x;
            o = y;
        }
        return b.toString();
    }

    private static void varint(StringBuilder b, long v) {
        v = v < 0 ? ~(v << 1) : v << 1;
        for (; v >= 0x20; v >>= 5) b.append((char) ((0x20 | (v & 0x1F)) + 63));
        b.append((char) (v + 63));
    }

    /** Descodifica a linha do Valhalla (6 casas decimais). Devolve {lats, lons} sem pontos perdidos. */
    static double[][] decode(String s) {
        double[] la = new double[s.length() / 2 + 1], lo = new double[la.length];
        int i = 0, n = 0;
        long a = 0, b = 0;
        while (i < s.length()) {
            for (int k = 0; k < 2; k++) {
                long r = 0;
                int sh = 0, c;
                do {
                    c = s.charAt(i++) - 63;
                    r |= (long) (c & 0x1F) << sh;
                    sh += 5;
                } while (c >= 0x20 && i < s.length());
                long d = (r & 1) != 0 ? ~(r >> 1) : r >> 1;
                if (k == 0) a += d; else b += d;
            }
            la[n] = a / 1e6;
            lo[n++] = b / 1e6;
        }
        return new double[][] {java.util.Arrays.copyOf(la, n), java.util.Arrays.copyOf(lo, n)};
    }

    /**
     * Junta uma manobra do Valhalla. type: tabela da documentacao da API.
     * Devolve a manobra criada, ou null se nao for preciso avisar o condutor.
     */
    Maneuver add(int type, int shapeIndex, double before, double after, int exit, String street, String instruction) {
        Maneuver m = new Maneuver();
        m.s = cum[Math.max(0, Math.min(cum.length - 1, shapeIndex))];
        m.end = m.s;
        m.angle = turn(before, after);
        m.kind = NavState.TURN;
        m.label = street.isEmpty() ? instruction : street;
        int want = 0;
        switch (type) {
            case 9: case 10: case 11: case 18: case 20: case 23: case 37: want = 1; break;
            case 14: case 15: case 16: case 19: case 21: case 24: case 38: want = -1; break;
            case 12: m.kind = NavState.UTURN; m.angle = 180; break;
            case 13: m.kind = NavState.UTURN; m.angle = -180; break;
            case 17: case 22: case 25: case 28: m.kind = NavState.STRAIGHT; break;
            case 26:
                m.kind = NavState.ROUNDABOUT;
                m.exit = exit;
                if (exit > 0) m.label = exit + ".ª saída · " + m.label;
                break;
            case 27: { // saida da rotunda: completa a manobra de entrada
                if (maneuvers.isEmpty()) return null;
                Maneuver in = maneuvers.get(maneuvers.size() - 1);
                if (in.kind != NavState.ROUNDABOUT) return null;
                in.angle = turn(in.angleIn, after);
                in.end = Math.max(in.s, m.s);
                if (!street.isEmpty()) in.label = (in.exit > 0 ? in.exit + ".ª saída · " : "") + street;
                return null;
            }
            case 4: case 5: case 6: m.kind = NavState.ARRIVE; m.angle = 0; m.s = m.end = total(); m.label = "Destino"; break;
            default: return null; // partida, continuar em frente...
        }
        // o tipo manda no lado; os rumos mandam no angulo
        if (want != 0 && m.angle * want < 15) m.angle = want * Math.max(30, Math.min(90, Math.abs(m.angle)));
        m.angleIn = before;
        maneuvers.add(m);
        return m;
    }
}
