package pt.motonav;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.util.Log;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.net.Socket;
import java.net.SocketException;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Pagina para controlar a app a partir de outro telemovel, na mesma rede Wi-Fi.
 * Desligada ate ser ativada na app, e protegida por um codigo que a placa mostra.
 */
final class Remote {
    static final int PORT = 8080;
    private static final int MAX_WRONG = 10;
    private static final long LOCKOUT = 60_000;

    private final Hub hub;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final SharedPreferences prefs;
    private final PowerManager.WakeLock wake;
    private final WifiManager wifi;
    private final WifiManager.WifiLock wifiLock;
    private final WifiManager.MulticastLock multicast;

    private RemoteServer server;
    private Mdns mdns;
    private NetworkInterface net;   // a rede Wi-Fi atual
    private String ip;              // endereco nessa rede; null = sem Wi-Fi
    private String problem;         // porque nao arrancou
    private int looks;              // tentativas de encontrar o hotspot
    private int wrong;              // codigos errados seguidos
    private long lockedUntil;

    Remote(Hub h) {
        hub = h;
        prefs = h.getSharedPreferences("app", Context.MODE_PRIVATE);
        wake = ((PowerManager) h.getSystemService(Context.POWER_SERVICE)).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "MotoNav:pagina");
        wake.setReferenceCounted(false);
        wifi = (WifiManager) h.getSystemService(Context.WIFI_SERVICE);
        wifiLock = wifi.createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "MotoNav:pagina");
        wifiLock.setReferenceCounted(false);
        multicast = wifi.createMulticastLock("MotoNav:pagina");
        multicast.setReferenceCounted(false);
    }

    // ---- ligar e desligar ----

    boolean on() { return prefs.getBoolean("remote", false); }

    void enable(boolean on) {
        prefs.edit().putBoolean("remote", on).apply();
        sync();
    }

    String code() {
        String c = prefs.getString("remoteCode", null);
        if (c == null) {
            c = String.valueOf(100_000 + new SecureRandom().nextInt(900_000));
            prefs.edit().putString("remoteCode", c).apply();
        }
        return c;
    }

    /** O que mostrar a quem quer abrir a pagina. */
    String status() {
        if (!on()) return "Desligado";
        if (problem != null) return problem;
        if (server == null) return "A arrancar";
        return ip == null ? "Sem Wi-Fi. Liga o hotspot do iPhone." : host() + ":" + PORT;
    }

    private String host() { return ip != null && ip.indexOf(':') < 0 ? ip : Mdns.NAME; }

    /** Acerta tudo com o estado da app. Pode ser chamado as vezes que for preciso. */
    void sync() {
        boolean want = on() && hub.service != null;
        if (want && server == null) start();
        if (!want && server != null) stop();
        boolean awake = server != null && (hub.board.ready() || hub.screen != null);
        if (awake != wifiLock.isHeld()) { if (awake) wifiLock.acquire(); else wifiLock.release(); }
        if (awake != multicast.isHeld()) { if (awake) multicast.acquire(); else multicast.release(); }
    }

    private void start() {
        try {
            server = new RemoteServer(PORT, Remote::local, this::handle);
            problem = null;
        } catch (IOException e) {
            Log.w("MotoNav", e);
            problem = "Não consegui abrir a página (porta " + PORT + " ocupada por outra app).";
            return;
        }
        ((ConnectivityManager) hub.getSystemService(Context.CONNECTIVITY_SERVICE)).registerNetworkCallback(
                new NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                        .removeCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN).build(), network);
        hub.registerReceiver(access, new IntentFilter("android.net.wifi.WIFI_AP_STATE_CHANGED"), Context.RECEIVER_EXPORTED);
        refresh();
    }

    private void stop() {
        ((ConnectivityManager) hub.getSystemService(Context.CONNECTIVITY_SERVICE)).unregisterNetworkCallback(network);
        hub.unregisterReceiver(access);
        server.close();
        server = null;
        if (mdns != null) mdns.close();
        mdns = null;
        net = null;
        ip = null;
        main.removeCallbacks(refresh);
        main.removeCallbacks(look);
        send();
    }

    // ---- rede ----

    private final Runnable refresh = this::refresh;

    private void soon() {
        main.removeCallbacks(refresh);
        main.postDelayed(refresh, 500);
    }

    private final ConnectivityManager.NetworkCallback network = new ConnectivityManager.NetworkCallback() {
        @Override public void onLinkPropertiesChanged(Network n, LinkProperties p) { soon(); }
        @Override public void onLost(Network n) { soon(); }
    };

    private final BroadcastReceiver access = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) { soon(); }
    };

    /** So redes locais: nunca a rede movel nem uma VPN. */
    private static boolean local(NetworkInterface n) {
        String s = n == null ? "" : n.getName();
        return s.startsWith("wlan") || s.startsWith("swlan") || s.startsWith("ap") || s.startsWith("eth");
    }

    private static boolean local(Socket s) {
        if (s.getInetAddress().isLoopbackAddress()) return true;
        try {
            return local(NetworkInterface.getByInetAddress(s.getLocalAddress()));
        } catch (SocketException e) { return false; }
    }

    private void refresh() {
        if (server == null) return;
        NetworkInterface found = null;
        String address = null;
        try {
            for (NetworkInterface n : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (!local(n) || !n.isUp()) continue;
                for (InetAddress a : Collections.list(n.getInetAddresses())) {
                    boolean v4 = a instanceof Inet4Address;
                    if (a.isLoopbackAddress() || (address != null && (!v4 || address.indexOf(':') < 0))) continue;
                    found = n;
                    address = a.getHostAddress();
                }
            }
        } catch (SocketException e) { Log.w("MotoNav", e); }
        boolean same = address == null ? ip == null : address.equals(ip);
        if (!same || (mdns == null && found != null)) {
            if (mdns != null) mdns.close();
            mdns = null;
            net = found;
            ip = address;
            if (net != null) {
                try {
                    mdns = new Mdns(net);
                } catch (IOException | RuntimeException e) { Log.w("MotoNav", e); } // resta o endereco em numeros
            }
        }
        send();
        search();
        hub.refresh();
    }

    /** Mostra na placa o codigo QR que abre a pagina. */
    void send() {
        if (server == null) hub.board.send(Packets.remote(on() ? 1 : 0, null, "", ""));
        else if (ip == null) hub.board.send(Packets.remote(1, null, "", ""));
        else hub.board.send(Packets.remote(2, Qr.encode("http://" + host() + ":" + PORT + "/#" + code()), host() + ":" + PORT, code()));
    }

    /** A placa acabou de se ligar: a mota esta a ser usada, por isso procura ja o hotspot. */
    void boardReady() {
        looks = 0;
        send();
        search();
    }

    private void search() {
        main.removeCallbacks(look);
        if (server != null && ip == null && hub.board.ready()) main.postDelayed(look, 1000);
    }

    private final Runnable look = new Runnable() {
        @SuppressWarnings("deprecation") // so para o Android reparar mais depressa numa rede guardada
        @Override public void run() {
            if (server == null || ip != null || !hub.board.ready() || looks++ > 20) return;
            wifi.startScan();
            main.postDelayed(this, 35_000);
        }
    };

    // ---- pedidos ----

    private <T> T onMain(Callable<T> c) throws Exception {
        java.util.concurrent.FutureTask<T> f = new java.util.concurrent.FutureTask<>(c);
        main.post(f);
        return f.get(5, TimeUnit.SECONDS);
    }

    private static RemoteServer.Response error(int status, String text) throws JSONException {
        return RemoteServer.Response.json(status, new JSONObject().put("error", text));
    }

    /** null = codigo certo. */
    private synchronized RemoteServer.Response refuse(String given) throws JSONException {
        long now = android.os.SystemClock.elapsedRealtime();
        if (now < lockedUntil) return error(429, "Demasiados códigos errados. Espera um minuto.");
        if (MessageDigest.isEqual(given.getBytes(StandardCharsets.UTF_8), code().getBytes(StandardCharsets.UTF_8))) { wrong = 0; return null; }
        if (!given.isEmpty() && ++wrong >= MAX_WRONG) { wrong = 0; lockedUntil = now + LOCKOUT; }
        return error(401, "Código errado");
    }

    private RemoteServer.Response file(String name, String type) throws IOException {
        try (InputStream in = hub.getAssets().open(name)) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[8192];
            for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n);
            return new RemoteServer.Response(200, type, o.toByteArray());
        }
    }

    private RemoteServer.Response handle(RemoteServer.Request r) throws Exception {
        boolean post = r.method.equals("POST");
        if (!post && !r.method.equals("GET") && !r.method.equals("HEAD")) return error(405, "Pedido desconhecido");
        if (!post && r.path.equals("/")) return file("remote.html", "text/html; charset=utf-8");
        if (!post && r.path.startsWith("/apple-touch-icon")) return file("icon.png", "image/png");
        if (!r.path.startsWith("/api/")) return error(404, "Não existe");
        RemoteServer.Response no = refuse(r.code);
        if (no != null) return no;
        wake.acquire(60_000); // acaba o que foi pedido, mesmo com o ecra desligado
        JSONObject in;
        try {
            in = r.body.isEmpty() ? new JSONObject() : new JSONObject(r.body);
        } catch (JSONException e) { return error(400, "Pedido inválido"); }
        switch ((post ? "POST " : "GET ") + r.path.substring(5)) {
            case "GET state": return RemoteServer.Response.json(200, onMain(this::state));
            case "GET places": return RemoteServer.Response.json(200, onMain(this::places));
            case "GET search": return search(r.query);
            case "POST link": return link(in.optString("text"));
            case "POST go": return act(() -> go(place(in)));
            case "POST stop": return act(() -> { service().cancel(); return null; });
            case "POST save": return act(() -> save(in.optString("as"), place(in)));
            case "POST options": return act(() -> {
                prefs.edit().putBoolean("highways", in.optBoolean("highways")).putBoolean("tolls", in.optBoolean("tolls")).apply();
                return null;
            });
            default: return error(404, "Não existe");
        }
    }

    private NavService service() {
        if (hub.service == null) throw new IllegalStateException("servico parado");
        return hub.service;
    }

    /** Corre na thread principal; a acao devolve o motivo se nao puder ser feita. */
    private RemoteServer.Response act(Callable<String> c) throws Exception {
        String e = onMain(c);
        return e == null ? RemoteServer.Response.json(200, new JSONObject().put("ok", true)) : error(400, e);
    }

    private static Router.Place place(JSONObject j) {
        Router.Place p = Router.Place.from(j);
        boolean ok = Math.abs(p.lat) <= 90 && Math.abs(p.lon) <= 180 && !p.name.trim().isEmpty(); // falso tambem sem coordenadas
        return ok ? p : null;
    }

    private String go(Router.Place p) {
        if (p == null) return "Esse destino não tem posição.";
        hub.places().addRecent(p);
        service().go(p);
        return null;
    }

    private String save(String as, Router.Place p) {
        if (p == null) return "Esse destino não tem posição.";
        Places l = hub.places();
        switch (as) {
            case Places.HOME: case Places.WORK: l.set(as, p); hub.sendFavorites(); break;
            case "favorite": l.setFavorite(p, true); break;
            case "forget": l.setFavorite(p, false); l.removeRecent(p); break;
            default: return "Pedido inválido";
        }
        hub.refresh();
        return null;
    }

    private JSONObject places() throws JSONException {
        Places l = hub.places();
        Router.Place home = l.get(Places.HOME), work = l.get(Places.WORK);
        return new JSONObject()
                .put("home", home == null ? JSONObject.NULL : home.json())
                .put("work", work == null ? JSONObject.NULL : work.json())
                .put("favorites", list(l.favorites()))
                .put("recents", list(l.recents()))
                .put("highways", prefs.getBoolean("highways", false))
                .put("tolls", prefs.getBoolean("tolls", false));
    }

    private static JSONArray list(List<Router.Place> l) throws JSONException {
        JSONArray a = new JSONArray();
        for (Router.Place p : l) a.put(p.json());
        return a;
    }

    private JSONObject state() throws JSONException {
        NavService s = service();
        s.warm();
        NavState n = hub.engine.state;
        boolean nav = hub.engine.running();
        int battery = ((BatteryManager) hub.getSystemService(Context.BATTERY_SERVICE)).getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
        JSONObject j = new JSONObject()
                .put("phase", s.planning() ? "planning" : nav ? "nav" : "idle")
                .put("board", hub.board.ready())
                .put("boardText", hub.board.status())
                .put("gps", s.hasFix())
                .put("canLocate", s.locates())
                .put("battery", battery)
                .put("problem", s.problem())
                .put("to", s.target());
        if (nav) j.put("nav", new JSONObject()
                .put("label", n.label).put("distance", Math.round(n.distance))
                .put("remaining", Math.round(n.remaining)).put("time", Math.round(n.remainingTime))
                .put("eta", n.etaMinutes).put("speed", Math.round(n.speedKmh)).put("limit", n.limit)
                .put("rerouting", n.rerouting).put("noGps", n.noGps).put("arrived", n.arrived)
                .put("ready", n.active));
        return j;
    }

    /** Pedidos a internet: a resposta chega na thread principal, por isso espera-se aqui. */
    private interface Ask<T> { void run(Router.Done<T> done); }

    private <T> T wait(Ask<T> a) throws Exception {
        CountDownLatch l = new CountDownLatch(1);
        Object[] r = new Object[2];
        main.post(() -> a.run((v, e) -> { r[0] = v; r[1] = e; l.countDown(); }));
        if (!l.await(30, TimeUnit.SECONDS)) throw new Refused("A internet está demasiado lenta.");
        if (r[1] != null) throw new Refused((String) r[1]);
        @SuppressWarnings("unchecked") T t = (T) r[0];
        return t;
    }

    private static final class Refused extends Exception { Refused(String s) { super(s); } }

    private RemoteServer.Response search(String query) throws Exception {
        String q = "";
        for (String p : query.split("&")) if (p.startsWith("q=")) q = URLDecoder.decode(p.substring(2), "UTF-8").trim();
        if (q.length() < 3) return RemoteServer.Response.json(200, new JSONArray());
        final String text = q;
        try {
            List<Router.Place> l = wait(d -> Router.search(text, hub.service == null ? null : hub.service.near(), d));
            return RemoteServer.Response.json(200, list(l));
        } catch (Refused e) { return error(502, e.getMessage()); }
    }

    /** Ligacao copiada do Google Maps. Sem coordenadas, devolve o nome para pesquisar. */
    private RemoteServer.Response link(String text) throws Exception {
        try {
            Router.Place p = wait(d -> Router.shared(text, d));
            if (!Double.isNaN(p.lat)) return RemoteServer.Response.json(200, p.json());
            if (p.name.length() < 3) return error(502, "Não consegui perceber que sítio é este.");
            return RemoteServer.Response.json(200, new JSONObject().put("search", p.name));
        } catch (Refused e) { return error(502, e.getMessage()); }
    }
}
