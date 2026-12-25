package pt.motonav;

import java.nio.charset.StandardCharsets;

/** Codigo QR de tamanho unico (versao 3, correcao M): 29x29 quadrados, ate 42 letras. */
final class Qr {
    static final int SIZE = 29;
    static final int MAX = 42;
    private static final int DATA = 44, CHECK = 26;

    private final boolean[][] dark = new boolean[SIZE][SIZE], fixed = new boolean[SIZE][SIZE];

    private Qr() {}

    /** Quadrados linha a linha, 8 por byte, a comecar no bit mais alto. */
    static byte[] encode(String text) {
        byte[] in = text.getBytes(StandardCharsets.UTF_8);
        if (in.length > MAX) throw new IllegalArgumentException("QR: " + in.length + " bytes");
        Qr q = new Qr();
        q.patterns();
        q.place(codewords(in));
        byte[] out = new byte[(SIZE * SIZE + 7) / 8];
        for (int i = 0; i < SIZE * SIZE; i++)
            if (q.dark[i / SIZE][i % SIZE]) out[i / 8] |= (byte) (0x80 >> (i % 8));
        return out;
    }

    // ---- dados e correcao de erros ----

    private static int[] codewords(byte[] in) {
        int[] c = new int[DATA + CHECK];
        c[0] = 0x40 | in.length >> 4; // modo de bytes e comprimento
        c[1] = (in.length & 15) << 4;
        for (int i = 0; i < in.length; i++) {
            c[i + 1] |= (in[i] & 0xFF) >> 4;
            c[i + 2] = (in[i] & 15) << 4;
        }
        for (int i = in.length + 2, k = 0; i < DATA; i++, k++) c[i] = k % 2 == 0 ? 0xEC : 0x11;

        int[] gen = new int[CHECK + 1]; // produto de (x - 2^i), do grau mais alto para o mais baixo
        gen[0] = 1;
        for (int i = 0, root = 1; i < CHECK; i++, root = mul(root, 2))
            for (int j = i + 1; j > 0; j--) gen[j] ^= mul(gen[j - 1], root);
        int[] rest = new int[DATA + CHECK];
        System.arraycopy(c, 0, rest, 0, DATA);
        for (int i = 0; i < DATA; i++) {
            int f = rest[i];
            for (int j = 0; j <= CHECK; j++) rest[i + j] ^= mul(gen[j], f);
        }
        System.arraycopy(rest, DATA, c, DATA, CHECK);
        return c;
    }

    private static int mul(int a, int b) {
        int r = 0;
        for (; b > 0; b >>= 1) {
            if ((b & 1) != 0) r ^= a;
            a <<= 1;
            if (a > 255) a ^= 0x11D;
        }
        return r;
    }

    // ---- desenho ----

    private void set(int r, int c, boolean on) {
        if (r < 0 || c < 0 || r >= SIZE || c >= SIZE) return;
        dark[r][c] = on;
        fixed[r][c] = true;
    }

    private void square(int row, int col, int radius, int light) {
        for (int r = -radius; r <= radius; r++)
            for (int c = -radius; c <= radius; c++) {
                int d = Math.max(Math.abs(r), Math.abs(c));
                set(row + r, col + c, d != light && d != 4);
            }
    }

    private void patterns() {
        for (int i = 0; i < SIZE; i++) { set(6, i, i % 2 == 0); set(i, 6, i % 2 == 0); }
        square(3, 3, 4, 2);
        square(3, SIZE - 4, 4, 2);
        square(SIZE - 4, 3, 4, 2);
        square(22, 22, 2, 1);
        final int format = 0b101010000010010; // correcao M, mascara 0
        for (int i = 0; i < 15; i++) {
            boolean on = (format >> i & 1) != 0;
            if (i < 6) set(i, 8, on); else if (i < 8) set(i + 1, 8, on); else set(SIZE - 15 + i, 8, on);
            if (i < 8) set(8, SIZE - 1 - i, on); else set(8, i == 8 ? 7 : 14 - i, on);
        }
        set(SIZE - 8, 8, true);
    }

    /** Em ziguezague, duas colunas de cada vez, a partir do canto inferior direito. */
    private void place(int[] c) {
        int bit = 0;
        boolean up = true;
        for (int col = SIZE - 1; col > 0; col -= 2, up = !up) {
            if (col == 6) col--;
            for (int i = 0; i < SIZE; i++) {
                int row = up ? SIZE - 1 - i : i;
                for (int x = col; x > col - 2; x--) {
                    if (fixed[row][x]) continue;
                    boolean on = bit < c.length * 8 && (c[bit / 8] >> (7 - bit % 8) & 1) != 0;
                    bit++;
                    dark[row][x] = on ^ (row + x) % 2 == 0;
                }
            }
        }
    }
}
