package pt.motonav;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Um sitio partilhado pelo Google Maps: abre a ligacao curta ate encontrar as coordenadas. */
final class SharedLink {
    private static final String NUM = "(-?\\d{1,3}(?:\\.\\d+)?)";
    private static final Pattern LINK = Pattern.compile("https?://\\S+");
    private static final Pattern PAIR = Pattern.compile("^\\s*(?:loc:)?" + NUM + "\\s*,[\\s+]*" + NUM + "\\s*$");
    private static final Pattern PIN = Pattern.compile("!3d" + NUM + "!4d" + NUM);
    private static final Pattern STOP = Pattern.compile("!1d" + NUM + "!2d" + NUM); // longitude primeiro
    private static final Pattern VIEW = Pattern.compile("/maps/@" + NUM + "," + NUM);
    private static final Pattern MARKER = Pattern.compile("markers=[^&\"\\\\]*?" + NUM + "(?:%2C|,)" + NUM, Pattern.CASE_INSENSITIVE);
    private static final Pattern GOOGLE = Pattern.compile("(.+\\.)?(goo\\.gl|share\\.google|google\\.(com|[a-z]{2}|com?\\.[a-z]{2}))");

    private String name = "";  // como se chama o sitio
    private String query = ""; // o que pesquisar, se nao houver coordenadas
    private double lat = Double.NaN, lon;

    private SharedLink() {}

    /** Um Place com coordenadas, ou so com o nome a pesquisar (lat = NaN). */
    static Router.Place resolve(String text) throws Exception {
        SharedLink l = new SharedLink();
        Matcher m = LINK.matcher(text);
        String url = m.find() ? m.group() : null;
        String label = (url == null ? text : text.substring(0, m.start())).trim();
        if (url == null) l.point(label);
        for (int hop = 0; url != null && hop < 7; hop++) {
            URL u = new URL(url.replaceFirst("^http:", "https:"));
            if (!GOOGLE.matcher(u.getHost()).matches()) break;
            if (u.getHost().startsWith("consent.")) { // pagina de cookies: o destino vem no endereco
                url = param(u.getQuery(), "continue");
                continue;
            }
            l.read(u);
            if (!Double.isNaN(l.lat)) break;
            url = l.follow(u);
        }
        Router.Place p = new Router.Place();
        p.lat = l.lat;
        p.lon = l.lon;
        String first = label.split("\n")[0].trim();
        p.name = !l.name.isEmpty() ? l.name : !first.isEmpty() ? first : "Ponto no mapa";
        if (Double.isNaN(l.lat)) p.name = !l.query.isEmpty() ? l.query : label.replaceAll("\\s*\n\\s*", ", ");
        return p;
    }

    /** O que se consegue saber so pelo endereco. */
    private void read(URL u) throws Exception {
        String path = u.getPath(), all = u.toString();
        for (String k : new String[] {"destination", "daddr", "query", "q"}) {
            String v = param(u.getQuery(), k);
            if (v == null || v.trim().isEmpty()) continue;
            if (!point(v)) text(v);
            return;
        }
        String[] parts = path.split("/");
        if (path.contains("/maps/dir/")) { // um trajeto: interessa o destino
            Matcher m = STOP.matcher(all);
            while (m.find()) set(m.group(2), m.group(1));
            String last = "";
            for (int i = 3; i < parts.length && !parts[i].startsWith("@") && !parts[i].startsWith("data="); i++) last = decode(parts[i]);
            if (!point(last)) text(last);
            return;
        }
        for (String kind : new String[] {"/maps/place/", "/maps/search/"}) {
            if (!path.contains(kind) || parts.length < 4) continue;
            String v = decode(parts[3]);
            if (!point(v)) text(v);
        }
        Matcher pin = PIN.matcher(all), view = VIEW.matcher(all);
        if (pin.find()) set(pin.group(1), pin.group(2)); else if (view.find()) set(view.group(1), view.group(2));
    }

    private void text(String v) {
        if (v.trim().isEmpty()) return;
        query = v.trim();
        // "38°42'25.1"N 9°08'08.5"W" nao e nome que se apresente
        name = query.contains("°") ? "" : query.split(",")[0].trim();
    }

    private boolean point(String v) {
        Matcher m = PAIR.matcher(v);
        return m.find() && set(m.group(1), m.group(2));
    }

    private boolean set(String a, String b) {
        double x = Double.parseDouble(a), y = Double.parseDouble(b);
        if (Math.abs(x) > 85 || Math.abs(y) > 180 || (x == 0 && y == 0)) return false;
        lat = x;
        lon = y;
        return true;
    }

    /** Endereco seguinte, ou null se ja for a pagina do sitio (onde se procura o marcador). */
    private String follow(URL u) throws Exception {
        HttpURLConnection c = (HttpURLConnection) u.openConnection();
        try {
            c.setInstanceFollowRedirects(false);
            c.setConnectTimeout(8000);
            c.setReadTimeout(12000);
            c.setRequestProperty("User-Agent", Router.USER_AGENT);
            c.setRequestProperty("Accept-Language", "pt-PT");
            int code = c.getResponseCode();
            String next = c.getHeaderField("Location");
            if (code >= 300 && code < 400 && next != null) return new URL(u, next).toString();
            if (code != 200) return null;
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            try (InputStream in = c.getInputStream()) {
                byte[] b = new byte[8192];
                for (int n; o.size() < 3_000_000 && (n = in.read(b)) > 0; ) o.write(b, 0, n);
            }
            page(new String(o.toByteArray(), StandardCharsets.UTF_8));
            return null;
        } finally {
            c.disconnect();
        }
    }

    private void page(String html) {
        Matcher m = MARKER.matcher(html);
        if (m.find()) { set(m.group(1), m.group(2)); return; }
        // varios sitios na pagina: nao se adivinha qual e
        m = PIN.matcher(html);
        String a = null, b = null;
        while (m.find()) {
            if (a != null && !(a.equals(m.group(1)) && b.equals(m.group(2)))) return;
            a = m.group(1);
            b = m.group(2);
        }
        if (a != null) set(a, b);
    }

    private static String param(String q, String key) throws Exception {
        if (q == null) return null;
        for (String p : q.split("&")) if (p.startsWith(key + "=")) return decode(p.substring(key.length() + 1));
        return null;
    }

    private static String decode(String s) throws Exception {
        try { return URLDecoder.decode(s, "UTF-8"); } catch (IllegalArgumentException e) { return s; }
    }
}
