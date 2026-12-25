package pt.motonav;

import java.util.List;

/** Segue uma rota segundo a segundo. Sem classes Android, para se poder testar no PC. */
final class NavEngine {
    interface Out {
        void send(byte[] packet);
        void needRoute(double lat, double lon, double course);
        /** Pede os limites de velocidade a partir dessa distancia; responde com limitsLoaded(). */
        void needLimits(RouteModel r, double from);
        /** Pede as ruas a volta desse troco; responde com streetsLoaded(). */
        void needStreets(RouteModel r, double from, double to);
    }

    static final class Fix {
        double lat, lon, accuracy, speed, course = -1;
        long timeMs;
    }

    private final Out out;
    private RouteModel route;
    private double s, maxS, travelled, oLa, oLo, windowEnd;
    private int off, routeId;
    private long lastReroute, arrivedAt, rerouteAt;
    private boolean rerouting, limitsBusy;
    private long limitsNext, limitsWait;

    private final Streets streets = new Streets();
    private boolean streetsBusy, streetsDirty;
    private long streetsNext, streetsWait;
    private double streetsTo, streetsAt; // ate onde foram pedidas; onde foram enviadas a placa
    private int frame, streetsId;        // muda quando muda a origem das coordenadas
    private String sentLabel = "";
    NavState state = new NavState();

    NavEngine(Out out) { this.out = out; }

    boolean running() { return route != null; }
    RouteModel route() { return route; }
    double position() { return s; }

    void start(RouteModel r, long now) {
        travelled = 0;
        arrivedAt = 0;
        lastReroute = now;
        follow(r);
    }

    void stop() {
        route = null;
        state = new NavState();
        out.send(Packets.state(state));
    }

    /** Rota nova depois de um engano; null se nao foi possivel calcular. */
    void rerouted(RouteModel r) {
        rerouting = false;
        if (r == null || route == null) return;
        travelled += maxS;
        follow(r);
    }

    private void follow(RouteModel r) {
        route = r;
        s = maxS = 0;
        off = 0;
        rerouting = false;
        limitsBusy = false;
        limitsNext = 0;
        limitsWait = 30_000;
        streetsBusy = false;
        streetsNext = 0;
        streetsWait = 20_000;
        streetsTo = 0;
        streetsNote = "";
        resend();
    }

    void limitsLoaded(RouteModel r, boolean ok, long now) {
        if (r != route) return; // entretanto a rota mudou
        limitsBusy = false;
        if (ok) { limitsWait = 30_000; return; }
        limitsNext = now + limitsWait; // sem rede ou servico ocupado: insiste cada vez menos
        limitsWait = Math.min(limitsWait * 2, 900_000);
    }

    /** Estado das ruas na placa, para mostrar na app. */
    String streetsNote = "";

    /** ways = null se o pedido falhou; error diz porque. */
    void streetsLoaded(RouteModel r, List<Streets.Way> ways, String error, double to, long now) {
        if (r != route) return;
        streetsBusy = false;
        if (ways == null) {
            streetsNote = "Ruas na placa: " + error;
            streetsNext = now + streetsWait;
            streetsWait = Math.min(streetsWait * 2, 600_000);
            return;
        }
        streetsWait = 20_000;
        streetsTo = to;
        streetsDirty = true;
        double[] p = route.at(s);
        streets.add(ways, p[0], p[1]);
    }

    private void updateStreets(long now) {
        if (!streetsBusy && now >= streetsNext && !rerouting && arrivedAt == 0 && streetsTo < route.total() - 1 && s > streetsTo - 1200) {
            streetsBusy = true;
            if (streetsNote.isEmpty()) streetsNote = "Ruas na placa: a carregar";
            double from = Math.max(streetsTo, s);
            out.needStreets(route, from, Math.min(route.total(), from + 2500));
        }
        if (!streetsDirty && Math.abs(s - streetsAt) < 300) return;
        streetsDirty = false;
        streetsAt = s;
        double[] c = route.at(s + 250);
        streetsId = (streetsId + 1) & 0xFF;
        List<int[]> pts = streets.near(c[0], c[1], oLa, oLo);
        if (streetsTo > 0) streetsNote = pts.isEmpty() ? "Ruas na placa: não há ruas aqui perto" : "Ruas na placa: " + pts.stream().filter(p -> p[2] == 0).count();
        for (byte[] b : Packets.streets(frame, streetsId, pts)) out.send(b);
    }

    /** A placa (re)ligou-se: precisa da rota outra vez. */
    void resend() {
        sentLabel = "";
        streetsDirty = true;
        streetsNext = 0;
        streetsWait = 20_000;
        if (route != null) sendWindow();
        else out.send(Packets.state(new NavState()));
    }

    private void sendWindow() {
        routeId = (routeId + 1) & 0xFF;
        double[] p = route.at(s);
        double[] v = RouteModel.local(p[0], p[1], oLa, oLo);
        if (frame == 0 || Math.max(Math.abs(v[0]), Math.abs(v[1])) > 20_000) { // so muda a origem quando tem de ser
            oLa = p[0];
            oLo = p[1];
            frame = frame % 255 + 1;
            streetsDirty = true;
        }
        windowEnd = Math.min(route.total(), s + 2600);
        for (byte[] b : Packets.route(routeId, route.window(s - 120, windowEnd, oLa, oLo, 200))) out.send(b);
    }

    /** Devolve false quando a viagem acabou. */
    boolean tick(Fix f, long now, int minuteOfDay) {
        if (route == null) return false;
        NavState n = new NavState();
        n.active = true;
        n.noGps = f == null || now - f.timeMs > 6000;
        double[] here = route.at(s);

        if (!n.noGps) {
            // procura perto de onde iamos; so depois na rota inteira
            RouteModel.Match m = route.match(f.lat, f.lon, s - 150, s + 400, f.speed > 2 ? f.course : -1, s + Math.max(0, f.speed));
            if (m == null || m.distance > 60) m = route.match(f.lat, f.lon, 0, Double.MAX_VALUE);
            double limit = Math.max(35, Math.min(80, f.accuracy * 1.5));
            if (m != null && m.distance <= limit) {
                s = m.s;
                here = new double[] {m.lat, m.lon};
                n.onRoute = true;
                off = 0;
                maxS = Math.max(maxS, s);
                if (maxS - s > 90) off = 3; // andamos para tras
            } else {
                here = new double[] {f.lat, f.lon};
                off++;
            }
            n.speedKmh = Math.max(0, f.speed) * 3.6;
            n.heading = n.onRoute ? route.bearing(s) : Math.max(0, f.course);
            if (rerouting && now - rerouteAt > 20_000) rerouting = false; // sem rede: tenta outra vez
            if (off >= 3 && !rerouting && arrivedAt == 0 && now - lastReroute > 10_000) {
                rerouting = true;
                lastReroute = rerouteAt = now;
                out.needRoute(f.lat, f.lon, f.speed > 2 ? f.course : -1);
            }
        }
        n.rerouting = rerouting;
        n.limit = n.onRoute ? route.limitAt(s) : 0;
        if (!limitsBusy && now >= limitsNext && !rerouting && arrivedAt == 0 && route.limitsTo < route.total() - 1 && s > route.limitsTo - 5000) {
            limitsBusy = true;
            out.needLimits(route, Math.max(route.limitsTo, s - 50));
        }

        RouteModel.Maneuver next = route.next(s);
        n.kind = next.kind;
        n.angle = next.angle;
        n.exit = next.exit;
        n.label = next.label;
        n.distance = Math.max(0, (s < next.s ? next.s : next.end) - s); // dentro da rotunda: ate a saida
        n.remaining = route.total() - s;
        n.remainingTime = route.travelTime * n.remaining / Math.max(1, route.total());
        n.etaMinutes = (int) ((minuteOfDay + Math.round(n.remainingTime / 60)) % 1440);
        n.progress = (travelled + s) / Math.max(1, travelled + route.total());
        if (arrivedAt == 0 && n.onRoute && n.remaining < 25) arrivedAt = now;
        n.arrived = arrivedAt != 0;

        if (s > windowEnd - 1800 && windowEnd < route.total()) sendWindow();
        double[] p = RouteModel.local(here[0], here[1], oLa, oLo);
        updateStreets(now);
        n.routeId = routeId;
        n.frame = frame;
        n.x = p[0];
        n.y = p[1];
        state = n;
        if (!n.label.equals(sentLabel)) {
            sentLabel = n.label;
            out.send(Packets.street(n.label));
        }
        out.send(Packets.state(n));
        return arrivedAt == 0 || now - arrivedAt < 20_000;
    }

    /** Posicao simulada, um segundo mais a frente na rota. */
    Fix simulate(long now) {
        double next = route.next(s).s;
        Fix f = new Fix();
        f.speed = next - s < 60 ? 7 : 15;
        double[] p = route.at(Math.min(route.total(), s + f.speed));
        f.lat = p[0];
        f.lon = p[1];
        f.accuracy = 5;
        f.course = route.bearing(s);
        f.timeMs = now;
        return f;
    }
}
