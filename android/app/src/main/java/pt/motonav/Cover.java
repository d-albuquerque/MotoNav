package pt.motonav;

/** Comprime a foto do contacto em blocos BC1: 4x4 pontos em 8 bytes. Sem classes Android, para se poder testar no PC. */
final class Cover {
    static final int SIZE = 360, PHOTO = 92; // iguais a COVER_BG e PHOTO_SIZE em cover.h (MotoGPS)

    private Cover() {}

    private static int c565(int r, int g, int b) {
        return (Math.round(r * 31 / 255f) << 11) | (Math.round(g * 63 / 255f) << 5) | Math.round(b * 31 / 255f);
    }

    private static int[] rgb(int c) {
        return new int[] {(c >> 11) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31};
    }

    static byte[] encode(int[] argb, int size) {
        byte[] out = new byte[size * size / 2];
        int o = 0;
        int[][] p = new int[16][3];
        for (int by = 0; by < size; by += 4) for (int bx = 0; bx < size; bx += 4) {
            double[] mean = new double[3];
            for (int i = 0; i < 16; i++) {
                int c = argb[(by + i / 4) * size + bx + i % 4];
                p[i][0] = (c >> 16) & 255;
                p[i][1] = (c >> 8) & 255;
                p[i][2] = c & 255;
                for (int k = 0; k < 3; k++) mean[k] += p[i][k] / 16.0;
            }
            double[] axis = axis(p, mean);
            int lo = 0, hi = 0; // os pontos extremos ao longo da direcao em que a cor mais varia
            double dl = 1e9, dh = -1e9;
            for (int i = 0; i < 16; i++) {
                double d = p[i][0] * axis[0] + p[i][1] * axis[1] + p[i][2] * axis[2];
                if (d < dl) { dl = d; lo = i; }
                if (d > dh) { dh = d; hi = i; }
            }
            int c0 = c565(p[hi][0], p[hi][1], p[hi][2]), c1 = c565(p[lo][0], p[lo][1], p[lo][2]);
            int[] a = rgb(c0), b = rgb(c1);
            int[] w = {3, 0, 2, 1};
            out[o++] = (byte) c0;
            out[o++] = (byte) (c0 >> 8);
            out[o++] = (byte) c1;
            out[o++] = (byte) (c1 >> 8);
            for (int y = 0; y < 4; y++) {
                int row = 0;
                for (int x = 0; x < 4; x++) {
                    int best = 0, be = Integer.MAX_VALUE;
                    for (int i = 0; i < 4; i++) {
                        int e = 0;
                        for (int k = 0; k < 3; k++) {
                            int v = (a[k] * w[i] + b[k] * (3 - w[i])) / 3 - p[y * 4 + x][k];
                            e += v * v;
                        }
                        if (e < be) { be = e; best = i; }
                    }
                    row |= best << (x * 2);
                }
                out[o++] = (byte) row;
            }
        }
        return out;
    }

    /** Direcao principal das cores do bloco (iteracao de potencias). */
    private static double[] axis(int[][] p, double[] mean) {
        double[][] m = new double[3][3];
        for (int[] q : p) for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) m[i][j] += (q[i] - mean[i]) * (q[j] - mean[j]);
        int k = m[0][0] > m[1][1] ? (m[0][0] > m[2][2] ? 0 : 2) : (m[1][1] > m[2][2] ? 1 : 2);
        double[] v = m[k].clone();
        for (int n = 0; n < 6; n++) {
            double[] r = new double[3];
            for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r[i] += m[i][j] * v[j];
            double len = Math.max(Math.abs(r[0]), Math.max(Math.abs(r[1]), Math.abs(r[2])));
            if (len < 1e-9) break;
            for (int i = 0; i < 3; i++) v[i] = r[i] / len;
        }
        return v;
    }
}
