package pt.motonav;

/**
 * Inclinacao da mota, com o telemovel preso em qualquer posicao. Sem classes
 * Android, para se poder testar no PC.
 *
 * Numa curva equilibrada a forca sentida aponta sempre para o assento, por isso
 * o acelerometro sozinho daria zero. A media dessa forca em andamento da o eixo
 * vertical da mota; a rotacao r a volta desse eixo e a velocidade v dao a
 * inclinacao: seno = v * r / g.
 */
final class LeanMeter {
    interface Out { void lean(int degrees); } // graus; positivo = direita

    static final double LIMIT = 40;           // a partir daqui aparece na placa
    private static final double REARM = 33;   // um segundo abaixo disto acaba a curva
    private static final double UPRIGHT = 15; // abaixo disto acaba logo: pode ser um S
    private static final double MAX = 65;
    private static final double G = 9.81;
    private static final double MOVING = 4;   // m/s; mais devagar as contas nao sao de fiar
    private static final double LEARN = 10;   // segundos em andamento ate conhecer a posicao do telemovel
    private static final double MEMORY = 300; // segundos de media para essa posicao
    private static final double PRIOR = 120;  // no inicio da viagem a media ainda diz pouco
    private static final double SMOOTH = 0.2;
    private static final double HOLD = 0.15;  // um buraco na estrada nao conta como inclinacao
    private static final double PEAK = 1.5;   // segundos a acompanhar a subida; a placa mostra durante 2

    private final Out out;
    private final double[] up = new double[3], recent = new double[3];
    private double learned, moved;            // segundos somados em cada caso
    private double sum;                       // da inclinacao, para a media da viagem
    private double speed, speedAt = -1e9, accelAt = -1, gyroAt = -1;
    private double a, b;                      // rotacao filtrada duas vezes
    private double overSince = -1, lowSince = -1e9, shownAt = -1e9;
    private int shown;
    private boolean armed = true;
    private double lean, max;

    LeanMeter(Out out) { this.out = out; }

    boolean ready() { return learned >= LEARN; }
    double degrees() { return lean; }
    double max() { return max; }              // a maior da viagem, para qualquer dos lados

    void reset() {
        learned = moved = sum = a = b = lean = max = 0;
        accelAt = gyroAt = overSince = -1;
        speedAt = shownAt = lowSince = -1e9;
        armed = true;
    }

    /** Velocidade do GPS, em m/s; t em segundos, o mesmo relogio dos sensores. */
    void speed(double v, double t) { speed = v; speedAt = t; }

    private boolean moving(double t) { return speed >= MOVING && t - speedAt < 3; }

    void accel(double x, double y, double z, double t) {
        double dt = accelAt < 0 ? 0 : Math.min(0.1, t - accelAt);
        accelAt = t;
        if (dt <= 0 || !moving(t)) return; // parada pode estar no descanso, que e inclinado
        double[] v = {x, y, z};
        double k = dt / Math.min(MEMORY, learned + dt), kr = dt / Math.min(5, learned + dt);
        for (int i = 0; i < 3; i++) {
            up[i] += (v[i] - up[i]) * k;
            recent[i] += (v[i] - recent[i]) * kr;
        }
        learned += dt;
        if (learned > LEARN && dot(up, recent) < 0.77 * norm(up) * norm(recent)) { // mais de 40 graus: mudou de sitio
            learned = 0;
            armed = true;
        }
    }

    void gyro(double x, double y, double z, double t) {
        double dt = gyroAt < 0 ? 0 : Math.min(0.1, t - gyroAt);
        gyroAt = t;
        if (dt <= 0) return;
        if (!ready() || !moving(t)) { a = b = lean = 0; overSince = -1; return; }
        double r = -(x * up[0] + y * up[1] + z * up[2]) / norm(up); // positivo = virar a direita
        double k = dt / (SMOOTH + dt);
        a += (r - a) * k;
        b += (a - b) * k;
        double top = Math.sin(Math.toRadians(MAX));
        double d = Math.toDegrees(Math.asin(Math.max(-top, Math.min(top, speed * b / G))));
        sum += Math.max(-8, Math.min(8, d)) * dt; // uma curva comprida nao pode puxar o zero para o lado dela
        moved += dt;
        lean = d - sum / (moved + PRIOR);
        report(t);
    }

    private void report(double t) {
        double now = Math.abs(lean);
        if (now >= REARM) lowSince = t;
        if (now < UPRIGHT || t - lowSince > 1) armed = true;
        if (now <= LIMIT) { overSince = -1; return; }
        if (overSince < 0) overSince = t;
        if (t - overSince < HOLD) return;
        max = Math.max(max, now);
        int deg = (int) Math.round(now);
        if (armed) {
            armed = false;
            shownAt = t;
        } else if (t - shownAt > PEAK || deg <= shown) return;
        shown = deg;
        out.lean(lean > 0 ? deg : -deg);
    }

    private static double dot(double[] p, double[] q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; }
    private static double norm(double[] p) { return Math.sqrt(dot(p, p)); }
}
