package pt.motonav;

import android.os.Handler;
import android.os.Looper;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.net.URLEncoder;
import java.net.UnknownHostException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Pesquisa de moradas (Photon) e rotas (Valhalla), com dados do OpenStreetMap. */
final class Router {
    // Servidores publicos gratuitos, para uso pessoal moderado.
    private static final String ROUTE = "https://valhalla1.openstreetmap.de/route?json=";
    private static final String SEARCH = "https://photon.komoot.io/api/?limit=8&q=";

    static final String USER_AGENT = "MotoNav/1.0 (projeto pessoal, visor para mota)";

    private static final String TRACE = "https://valhalla1.openstreetmap.de/trace_attributes";
    // Regras: https://operations.osmfoundation.org/policies/vector/
    private static final String STREETS = "https://vector.openstreetmap.org/shortbread_v1/";
    private static final double LIMITS_CHUNK = 30_000; // metros de rota por pedido de limites

    interface Done<T> { void done(T result, String error); }

    static final class Place {
        String name = "", detail = "";
        double lat, lon;

        JSONObject json() throws JSONException {
            return new JSONObject().put("n", name).put("d", detail).put("a", lat).put("o", lon);
        }

        static Place from(JSONObject j) {
            Place p = new Place();
            p.name = j.optString("n");
            p.detail = j.optString("d");
            p.lat = j.optDouble("a");
            p.lon = j.optDouble("o");
            return p;
        }

        @Override public String toString() { return detail.isEmpty() ? name : name + "\n" + detail; }
    }

    private static final ExecutorService pool = Executors.newFixedThreadPool(2);
    private static final Handler main = new Handler(Looper.getMainLooper());

    private Router() {}

    private interface Job<T> { T run() throws Exception; }

    private static final String OFFLINE = "Sem internet, ou o serviço de mapas não foi encontrado.",
            SLOW = "O serviço de mapas demorou demasiado a responder.", BROKEN = "Falhou a ligação ao serviço de mapas";

    /** Falhas que podem passar sozinhas, por exemplo enquanto o Wi-Fi acorda. */
    static boolean passing(String error) {
        return OFFLINE.equals(error) || SLOW.equals(error) || (error != null && error.startsWith(BROKEN));
    }

    private static <T> void async(Job<T> job, Done<T> done) {
        pool.execute(() -> {
            T r = null;
            String err = null;
            try {
                r = job.run();
            } catch (UnknownHostException e) {
                err = OFFLINE;
            } catch (SocketTimeoutException e) {
                err = SLOW;
            } catch (IOException e) {
                err = BROKEN + " (" + e.getClass().getSimpleName() + ").";
            } catch (Exception e) {
                err = e.getMessage() == null ? "Resposta inesperada do serviço de mapas." : e.getMessage();
            }
            final T fr = r;
            final String fe = err;
            main.post(() -> done.done(fr, fe));
        });
    }

    private static JSONObject get(String url) throws Exception { return http(url, null, null); }

    private static JSONObject http(String url, String type, String post) throws Exception {
        return new JSONObject(new String(bytes(url, type, post), StandardCharsets.UTF_8));
    }

    private static byte[] bytes(String url, String type, String post) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        try {
            c.setConnectTimeout(8000);
            c.setReadTimeout(12000);
            c.setRequestProperty("User-Agent", USER_AGENT);
            if (post != null) {
                c.setDoOutput(true);
                c.setRequestProperty("Content-Type", type);
                try (OutputStream o = c.getOutputStream()) { o.write(post.getBytes(StandardCharsets.UTF_8)); }
            }
            boolean ok = c.getResponseCode() == 200;
            InputStream in = ok ? c.getInputStream() : c.getErrorStream();
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[8192];
            for (int n; in != null && (n = in.read(b)) > 0; ) o.write(b, 0, n);
            if (ok) return o.toByteArray();
            throw new IllegalStateException(explain(c.getResponseCode(), new String(o.toByteArray(), StandardCharsets.UTF_8)));
        } finally {
            c.disconnect();
        }
    }

    /** Motivo de uma recusa. Os numeros sao os "error_code" do Valhalla. */
    static String explain(int http, String body) {
        if (http == 429) return "O serviço de mapas está ocupado. Tenta daqui a pouco.";
        int code = 0;
        try { code = new JSONObject(body).optInt("error_code"); } catch (JSONException e) { /* resposta sem JSON */ }
        switch (code) {
            case 154: return "O destino está longe demais para o serviço de rotas.";
            case 170: case 442: return "Não há caminho por estrada entre a tua posição e o destino.";
            case 171: return "Não há nenhuma estrada perto da tua posição ou do destino.";
            default: return "O serviço de mapas recusou o pedido (HTTP " + http + (code > 0 ? ", código " + code : "") + ").";
        }
    }

    /** Sitio partilhado por outra app, como o Google Maps. */
    static void shared(String text, Done<Place> done) { async(() -> SharedLink.resolve(text), done); }

    static void search(String text, double[] near, Done<List<Place>> done) {
        async(() -> {
            String u = SEARCH + URLEncoder.encode(text, "UTF-8");
            if (near != null) u += "&lat=" + near[0] + "&lon=" + near[1];
            JSONArray f = get(u).getJSONArray("features");
            List<Place> out = new ArrayList<>();
            for (int i = 0; i < f.length(); i++) {
                JSONObject p = f.getJSONObject(i).getJSONObject("properties");
                JSONArray c = f.getJSONObject(i).getJSONObject("geometry").getJSONArray("coordinates");
                Place r = new Place();
                r.lon = c.getDouble(0);
                r.lat = c.getDouble(1);
                String street = (p.optString("street") + " " + p.optString("housenumber")).trim();
                r.name = p.optString("name");
                if (r.name.isEmpty()) { r.name = street; street = ""; }
                r.detail = join(street, p.optString("city"), p.optString("state"), p.optString("country"));
                if (!r.name.isEmpty()) out.add(r);
            }
            return out;
        }, done);
    }

    private static String join(String... parts) {
        StringBuilder b = new StringBuilder();
        for (String p : parts) if (!p.isEmpty()) b.append(b.length() > 0 ? ", " : "").append(p);
        return b.toString();
    }

    static void route(double lat, double lon, double course, Place to, boolean noHighways, boolean noTolls, Done<RouteModel> done) {
        async(() -> {
            JSONObject from = new JSONObject().put("lat", lat).put("lon", lon);
            if (course >= 0) from.put("heading", Math.round(course)); // nao mandar fazer inversao de marcha
            // evitar portagens so esta documentado para o perfil "auto"
            String costing = noTolls ? "auto" : "motorcycle";
            JSONObject opt = new JSONObject();
            if (noHighways) opt.put("use_highways", 0.0);
            if (noTolls) opt.put("use_tolls", 0.0);
            JSONObject rq = new JSONObject()
                    .put("locations", new JSONArray().put(from).put(new JSONObject().put("lat", to.lat).put("lon", to.lon)))
                    .put("costing", costing)
                    .put("costing_options", new JSONObject().put(costing, opt))
                    .put("units", "kilometers")
                    .put("language", "pt-PT");
            RouteModel r = parse(get(ROUTE + URLEncoder.encode(rq.toString(), "UTF-8")));
            r.costing = costing;
            return r;
        }, done);
    }

    /** Junta a rota os limites de velocidade dos proximos quilometros. So conhece os que estao marcados no OpenStreetMap. */
    static void limits(RouteModel r, double from, Done<Boolean> done) {
        int i0 = 0, i1;
        while (i0 + 2 < r.cum.length && r.cum[i0 + 1] <= from) i0++;
        i1 = i0 + 1;
        while (i1 + 1 < r.cum.length && r.cum[i1] < from + LIMITS_CHUNK) i1++;
        final int a = i0, b = i1;
        async(() -> {
            JSONArray want = new JSONArray().put("edge.speed_limit").put("edge.begin_shape_index").put("edge.end_shape_index").put("shape");
            return spans(r, r.cum[a], http(TRACE, "application/json", new JSONObject()
                    .put("encoded_polyline", r.encode(a, b))
                    .put("shape_match", "walk_or_snap")
                    .put("costing", r.costing)
                    .put("units", "kilometers")
                    .put("filters", new JSONObject().put("attributes", want).put("action", "include")).toString()));
        }, (l, e) -> {
            if (l != null) {
                for (double[] s : l) r.setLimit(s[0], s[1], (int) s[2]);
                r.limitsTo = r.cum[b];
            }
            done.done(l == null ? null : true, e);
        });
    }

    /** Ruas a volta de um troco da rota, do mapa vetorial do OpenStreetMap. */
    static void streets(RouteModel r, double from, double to, Done<List<Streets.Way>> done) {
        async(() -> {
            List<Streets.Way> out = new ArrayList<>();
            for (List<Integer> t : Streets.tiles(r, from, to)) {
                byte[] b = bytes(STREETS + Streets.ZOOM + "/" + t.get(0) + "/" + t.get(1) + ".mvt", null, null);
                out.addAll(Streets.parse(b, t.get(0), t.get(1)));
            }
            return out;
        }, done);
    }

    /** Resposta do trace_attributes -> {inicio, fim, km/h} em metros de rota. */
    static List<double[]> spans(RouteModel r, double from, JSONObject j) throws JSONException {
        double[][] p = RouteModel.decode(j.getString("shape"));
        RouteModel m = new RouteModel(p[0], p[1], 0);
        JSONArray edges = j.getJSONArray("edges");
        List<double[]> out = new ArrayList<>();
        for (int i = 0; i < edges.length(); i++) {
            JSONObject e = edges.getJSONObject(i);
            int kmh = e.optInt("speed_limit", 0); // falta, ou "unlimited"
            if (kmh <= 0 || kmh > 200) continue;
            RouteModel.Match a = near(r, m, from, e.optInt("begin_shape_index")), b = near(r, m, from, e.optInt("end_shape_index"));
            if (a != null && b != null && b.s > a.s) out.add(new double[] {a.s, b.s, kmh});
        }
        return out;
    }

    /** Onde fica na rota um ponto da linha devolvida, que pode nao ser exatamente igual. */
    private static RouteModel.Match near(RouteModel r, RouteModel m, double from, int i) {
        if (i < 0 || i >= m.cum.length) return null;
        double s = from + m.cum[i];
        RouteModel.Match x = r.match(m.lat[i], m.lon[i], s - 60 - m.cum[i] * 0.01, s + 60 + m.cum[i] * 0.01);
        return x == null || x.distance > 25 ? null : x;
    }

    static RouteModel parse(JSONObject j) throws JSONException {
        JSONObject trip = j.getJSONObject("trip"), leg = trip.getJSONArray("legs").getJSONObject(0);
        double[][] pts = RouteModel.decode(leg.getString("shape"));
        if (pts[0].length < 2) throw new IllegalStateException("Já estás no destino.");
        RouteModel r = new RouteModel(pts[0], pts[1], trip.getJSONObject("summary").getDouble("time"));
        JSONArray ms = leg.getJSONArray("maneuvers");
        for (int i = 0; i < ms.length(); i++) {
            JSONObject m = ms.getJSONObject(i);
            JSONArray names = m.optJSONArray("begin_street_names");
            if (names == null) names = m.optJSONArray("street_names");
            double before = m.optDouble("bearing_before", 0);
            r.add(m.getInt("type"), m.optInt("begin_shape_index"), before, m.optDouble("bearing_after", before),
                    m.optInt("roundabout_exit_count"), names == null ? "" : names.optString(0), m.optString("instruction"));
        }
        int last = r.maneuvers.size() - 1;
        if (last < 0 || r.maneuvers.get(last).kind != NavState.ARRIVE) r.add(4, pts[0].length - 1, 0, 0, 0, "", "");
        return r;
    }
}
