package pt.motonav;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.provider.Settings;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.InputMethodManager;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import android.widget.Toast;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

public final class MainActivity extends Activity implements LocationListener {
    private final Handler main = new Handler(Looper.getMainLooper());
    private SharedPreferences prefs;
    private TextView status, big, small;
    private Button battery, access, remote, go, sim, cancel, again, home, work, star;
    private EditText search;
    private ListView list;
    private RouteView view;
    private CheckBox highways, tolls;
    private LinearLayout options, quick;
    private ArrayAdapter<Router.Place> places;
    private Places saved;
    private String saving;    // a escolher a morada de casa ou do trabalho
    private boolean oneTouch; // destino rapido: arranca sozinho quando houver rota
    private int countdown;

    private Location here;
    private Router.Place dest;
    private RouteModel route;
    private boolean calculating;
    private String problem;   // porque nao ha rota
    private Location asked;   // posicao usada no ultimo pedido de rota
    private int request, searching, sharing; // ignoram respostas de pedidos antigos

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences("app", MODE_PRIVATE);
        saved = new Places(prefs);
        build();
        askPermissions();
        // ao voltar a app pelos recentes, o Android repete a ultima partilha
        if (b == null && (getIntent().getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) == 0) open(getIntent());
    }

    // ---- ecra ----

    private int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }

    private TextView label(float size, int color) {
        TextView t = new TextView(this);
        t.setTextSize(size);
        t.setTextColor(color);
        return t;
    }

    private Button button(LinearLayout p, String text, Runnable r) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(v -> r.run());
        p.addView(b, new LinearLayout.LayoutParams(0, dp(56), 1));
        return b;
    }

    private void build() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(0xFF101417);
        root.setPadding(dp(16), dp(16), dp(16), dp(16));
        root.setFitsSystemWindows(true);

        LinearLayout top = new LinearLayout(this);
        top.setGravity(Gravity.CENTER_VERTICAL);
        status = label(15, 0xFFB8C2C7);
        status.setOnClickListener(v -> testLean());
        top.addView(status, new LinearLayout.LayoutParams(0, -2, 1));
        again = new Button(this);
        again.setText("Procurar");
        again.setAllCaps(false);
        again.setOnClickListener(v -> Hub.get(this).board.searchAgain());
        top.addView(again);
        root.addView(top);

        access = new Button(this);
        access.setText("Permitir chamadas, mensagens e música");
        access.setAllCaps(false);
        access.setOnClickListener(v -> startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)));
        root.addView(access, new LinearLayout.LayoutParams(-1, -2));

        battery = new Button(this);
        battery.setText("Permitir que funcione com o ecrã desligado");
        battery.setAllCaps(false);
        battery.setOnClickListener(v -> allowBackground());
        root.addView(battery, new LinearLayout.LayoutParams(-1, -2));

        remote = new Button(this);
        remote.setAllCaps(false);
        remote.setOnClickListener(v -> remoteMenu());
        root.addView(remote, new LinearLayout.LayoutParams(-1, -2));

        search = new EditText(this);
        search.setHint("Para onde vamos?");
        search.setSingleLine();
        search.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int a, int c, int d) {}
            @Override public void onTextChanged(CharSequence s, int a, int c, int d) {}
            @Override public void afterTextChanged(Editable e) {
                main.removeCallbacks(lookup);
                main.postDelayed(lookup, 600); // so pesquisa quando paras de escrever
            }
        });
        search.setOnFocusChangeListener((v, f) -> refresh());
        root.addView(search, new LinearLayout.LayoutParams(-1, dp(56)));

        quick = new LinearLayout(this);
        home = button(quick, "", () -> quick(Places.HOME));
        work = button(quick, "", () -> quick(Places.WORK));
        home.setOnLongClickListener(v -> { define(Places.HOME); return true; });
        work.setOnLongClickListener(v -> { define(Places.WORK); return true; });
        root.addView(quick, new LinearLayout.LayoutParams(-1, -2));

        places = new ArrayAdapter<Router.Place>(this, android.R.layout.simple_list_item_1) {
            @Override public View getView(int i, View v, ViewGroup g) {
                TextView t = (TextView) super.getView(i, v, g);
                Router.Place p = getItem(i);
                if (saved.isFavorite(p)) t.setText("★ " + p);
                return t;
            }
        };
        list = new ListView(this);
        list.setAdapter(places);
        list.setOnItemClickListener((p, v, i, id) -> {
            Router.Place t = places.getItem(i);
            choose(t, saving == null && saved.isFavorite(t));
        });
        list.setOnItemLongClickListener((p, v, i, id) -> { menu(places.getItem(i)); return true; });
        root.addView(list, new LinearLayout.LayoutParams(-1, 0, 1));

        view = new RouteView(this);
        view.setOnTouchListener((v, e) -> { stopCountdown(); return false; });
        root.addView(view, new LinearLayout.LayoutParams(-1, 0, 1));
        big = label(34, 0xFFFFFFFF);
        big.setGravity(Gravity.CENTER);
        root.addView(big);
        small = label(17, 0xFFB8C2C7);
        small.setGravity(Gravity.CENTER);
        small.setPadding(0, 0, 0, dp(8));
        root.addView(small, new LinearLayout.LayoutParams(-1, -2));

        options = new LinearLayout(this);
        highways = check("Evitar autoestradas", "highways");
        tolls = check("Evitar portagens", "tolls");
        root.addView(options);
        star = new Button(this);
        star.setAllCaps(false);
        star.setOnClickListener(v -> {
            stopCountdown();
            saved.setFavorite(dest, !saved.isFavorite(dest));
            refresh();
        });
        root.addView(star, new LinearLayout.LayoutParams(-1, dp(48)));

        LinearLayout row = new LinearLayout(this);
        cancel = button(row, "Cancelar", this::cancel);
        sim = button(row, "Simular", () -> begin(true));
        go = button(row, "Iniciar", () -> { if (route == null) plan(); else begin(false); });
        root.addView(row, new LinearLayout.LayoutParams(-1, -2));

        TextView credit = label(11, 0xFF7A858A);
        credit.setText("Mapas © colaboradores do OpenStreetMap. Rotas: Valhalla (FOSSGIS). Pesquisa: Photon (komoot).");
        root.addView(credit);
        setContentView(root);
    }

    private CheckBox check(String text, String key) {
        CheckBox c = new CheckBox(this);
        c.setText(text);
        c.setChecked(prefs.getBoolean(key, false));
        c.setOnCheckedChangeListener((v, on) -> { prefs.edit().putBoolean(key, on).apply(); stopCountdown(); plan(); });
        options.addView(c, new LinearLayout.LayoutParams(0, dp(48), 1));
        return c;
    }

    /** Tocar no estado mostra na placa um angulo de exemplo, para ver o aviso sem sair da garagem. */
    private void testLean() {
        Hub h = Hub.get(this);
        if (!h.board.ready()) return;
        h.board.send(Packets.lean(42));
        Toast.makeText(this, "Exemplo enviado para a placa: 42°", Toast.LENGTH_SHORT).show();
    }

    private static void show(View v, boolean on) { v.setVisibility(on ? View.VISIBLE : View.GONE); }

    private void refresh() {
        Hub h = Hub.get(this);
        boolean nav = h.engine.running(), picking = !nav && dest == null;
        status.setText(h.board.status() + (nav && h.board.ready() ? "\n" + h.engine.streetsNote : "") + (h.board.ready() ? "\n" + h.lean.status() : ""));
        status.setTextColor(h.board.ready() ? 0xFF00E08A : 0xFFFF8C00);
        show(again, !h.board.ready());
        show(access, h.phone == null);
        show(battery, !unrestricted());
        show(remote, picking && saving == null);
        remote.setText(h.remote.on() ? "Controlo pelo iPhone: " + h.remote.status() : "Controlar a partir do iPhone");
        show(search, picking);
        show(list, picking);
        show(quick, picking && saving == null);
        search.setHint(saving == null ? "Para onde vamos?" : saving.equals(Places.HOME) ? "Qual é a morada de casa?" : "Qual é a morada do trabalho?");
        home.setText(saved.get(Places.HOME) == null ? "Definir casa" : "Casa");
        work.setText(saved.get(Places.WORK) == null ? "Definir trabalho" : "Trabalho");
        show(star, !nav && dest != null);
        if (dest != null) star.setText(saved.isFavorite(dest) ? "★ Tirar dos favoritos" : "☆ Guardar nos favoritos");
        show(view, !picking);
        show(big, !picking);
        show(small, !picking);
        show(options, !nav && dest != null);
        show(cancel, !picking || saving != null);
        show(sim, !nav && dest != null);
        show(go, !nav && dest != null);
        cancel.setText(nav ? "Terminar" : "Cancelar");
        go.setText(route == null && problem != null ? "Tentar de novo" : countdown > 0 ? "Iniciar (" + countdown + ")" : "Iniciar");
        go.setEnabled(route != null || problem != null);
        sim.setEnabled(route != null);
        if (nav) {
            NavState s = h.engine.state;
            view.follow(h.engine.route(), h.engine.position(), s);
            big.setText(distance(s.distance));
            small.setText((s.rerouting ? "A recalcular a rota" : s.noGps ? "À espera do GPS" : s.label)
                    + "\n" + time(s.remainingTime) + ", " + distance(s.remaining));
        } else if (dest != null) {
            view.preview(route, dest.lat, dest.lon);
            big.setText(route == null ? (here == null ? "Sem posição" : calculating ? "A calcular" : "Sem rota") : time(route.travelTime) + ", " + distance(route.total()));
            String why = route != null ? null : here == null
                    ? (has(Manifest.permission.ACCESS_FINE_LOCATION) ? "À espera do GPS. Confirma que a localização está ligada."
                                                                     : "Falta a permissão de localização precisa.")
                    : problem;
            small.setText(why == null ? dest.name : dest.name + "\n" + why);
        }
    }

    private static String distance(double m) {
        if (m < 995) return Math.round(m / 10) * 10 + " m";
        return String.format(new Locale("pt", "PT"), m < 9950 ? "%.1f km" : "%.0f km", m / 1000);
    }

    private static String time(double s) {
        long m = Math.round(s / 60);
        return m < 60 ? m + " min" : m / 60 + " h " + m % 60 + " min";
    }

    private void toast(String t) { Toast.makeText(this, t, Toast.LENGTH_LONG).show(); }

    // ---- pesquisa ----

    private final Runnable lookup = () -> {
        String q = search.getText().toString().trim();
        if (q.length() < 3) { showRecents(); return; }
        final int id = ++searching;
        Router.search(q, here == null ? null : new double[] {here.getLatitude(), here.getLongitude()}, (r, e) -> {
            if (id != searching || isDestroyed()) return;
            if (e != null) { toast(e); return; }
            int comma = q.indexOf(',');
            if (r.isEmpty() && comma > 0) { search.setText(q.substring(comma + 1).trim()); return; } // sem o nome, so a morada
            places.clear();
            places.addAll(r);
        });
    };

    private void showRecents() {
        searching++;
        places.clear();
        places.addAll(saved.favorites());
        places.addAll(saved.recents());
    }

    // ---- destinos rapidos ----

    private void quick(String key) {
        Router.Place p = saved.get(key);
        if (p == null) define(key); else choose(p, true);
    }

    /** A proxima morada escolhida fica guardada como casa ou trabalho. */
    private void define(String key) {
        saving = key;
        search.setText("");
        refresh();
        search.requestFocus();
        ((InputMethodManager) getSystemService(INPUT_METHOD_SERVICE)).showSoftInput(search, 0);
    }

    private void menu(Router.Place p) {
        if (p == null) return;
        boolean fav = saved.isFavorite(p), recent = saved.recents().stream().anyMatch(r -> Places.same(r, p));
        List<String> names = new ArrayList<>();
        names.add("Usar como casa");
        names.add("Usar como trabalho");
        names.add(fav ? "Tirar dos favoritos" : "Guardar nos favoritos");
        if (recent) names.add("Apagar dos recentes");
        new AlertDialog.Builder(this).setTitle(p.name).setItems(names.toArray(new String[0]), (d, i) -> {
            if (i == 0) saved.set(Places.HOME, p);
            if (i == 1) saved.set(Places.WORK, p);
            if (i == 2) saved.setFavorite(p, !fav);
            if (i == 3) saved.removeRecent(p);
            if (i < 2) { saving = null; Hub.get(this).sendFavorites(); }
            if (search.getText().toString().trim().length() < 3) showRecents(); else places.notifyDataSetChanged();
            refresh();
        }).show();
    }

    private final Runnable count = new Runnable() {
        @Override public void run() {
            if (countdown <= 0) return;
            if (--countdown == 0) begin(false); else main.postDelayed(this, 1000);
            refresh();
        }
    };

    private void stopCountdown() {
        main.removeCallbacks(count);
        oneTouch = false;
        if (countdown == 0) return;
        countdown = 0;
        refresh();
    }

    private void choose(Router.Place p, boolean start) {
        if (p == null) return;
        stopCountdown();
        main.removeCallbacks(lookup);
        searching++;
        sharing++;
        if (saving != null) {
            saved.set(saving, p);
            Hub.get(this).sendFavorites();
            toast(saving.equals(Places.HOME) ? "Casa guardada." : "Trabalho guardado.");
            saving = null;
            search.setText("");
            showRecents();
            refresh();
            return;
        }
        saved.addRecent(p);
        ((InputMethodManager) getSystemService(INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(search.getWindowToken(), 0);
        dest = p;
        oneTouch = start;
        plan();
    }

    /** Sitio partilhado pelo Google Maps: a ligacao curta tem de ser aberta para saber onde fica. */
    private void openShared(String text) {
        if (text == null || text.trim().isEmpty()) return;
        if (Hub.get(this).engine.running()) { toast("Termina a navegação antes de escolher outro destino."); return; }
        cancel();
        final int id = ++sharing;
        toast("A abrir o sítio partilhado…");
        Router.shared(text, (p, e) -> {
            if (id != sharing || isDestroyed()) return; // entretanto escolheste outra coisa
            if (e != null) { toast(e); return; }
            if (!Double.isNaN(p.lat)) { choose(p, false); return; }
            if (p.name.length() < 3) { toast("Não consegui perceber que sítio é este."); return; }
            toast("A partilha não traz a posição exata. Escolhe o sítio na lista.");
            search.setText(p.name);
        });
    }

    /** Destino vindo de outra app: geo:38.7,-9.1 ou geo:0,0?q=... */
    private void open(Intent i) {
        if (i != null && Intent.ACTION_SEND.equals(i.getAction())) { openShared(i.getStringExtra(Intent.EXTRA_TEXT)); return; }
        Uri u = i == null ? null : i.getData();
        if (u == null || !"geo".equals(u.getScheme()) || Hub.get(this).engine.running()) return;
        String s = Uri.decode(u.getSchemeSpecificPart());
        int k = s.indexOf("q=");
        String q = k >= 0 ? s.substring(k + 2) : "";
        String coords = q.matches("^-?\\d+\\.?\\d*,\\s*-?\\d+.*") ? q : s;
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("^(-?\\d+\\.?\\d*),\\s*(-?\\d+\\.?\\d*)").matcher(coords);
        if (m.find() && Math.abs(Double.parseDouble(m.group(1))) > 0.001) {
            Router.Place p = new Router.Place();
            p.lat = Double.parseDouble(m.group(1));
            p.lon = Double.parseDouble(m.group(2));
            int a = q.indexOf('('), z = q.lastIndexOf(')');
            p.name = a >= 0 && z > a ? q.substring(a + 1, z) : "Ponto no mapa";
            saving = null;
            choose(p, false);
        } else if (!q.isEmpty()) {
            stopCountdown();
            saving = null;
            dest = null;
            search.setText(q);
        }
    }

    // ---- controlo pelo iPhone ----

    private boolean alwaysLocates() {
        return Build.VERSION.SDK_INT < 29 || has(Manifest.permission.ACCESS_BACKGROUND_LOCATION);
    }

    private void remoteMenu() {
        Remote r = Hub.get(this).remote;
        AlertDialog.Builder b = new AlertDialog.Builder(this).setTitle("Controlar a partir do iPhone").setNegativeButton("Fechar", null);
        if (!r.on()) {
            b.setMessage("Escolhe o destino e controla a navegação numa página que abre no iPhone, com este telemóvel guardado.\n\n"
                    + "Os dois têm de estar na mesma rede: normalmente, o hotspot do iPhone.");
            b.setPositiveButton("Ativar", (d, i) -> { r.enable(true); refresh(); if (!alwaysLocates()) askAlways(); });
        } else {
            b.setMessage("Na placa, desliza até à página iPhone e aponta a câmara do iPhone ao código QR.\n\n"
                    + "Ou escreve no Safari:\nhttp://" + Mdns.NAME + ":" + Remote.PORT + "\n\nEndereço: " + r.status() + "\nCódigo: " + r.code()
                    + (alwaysLocates() ? "" : "\n\nFalta permitir a localização sempre. Sem isso, se este telemóvel reiniciar, não há navegação até abrires a app."));
            b.setPositiveButton("Desativar", (d, i) -> { r.enable(false); refresh(); });
            if (!alwaysLocates()) b.setNeutralButton("Permitir localização", (d, i) -> askAlways());
        }
        b.show();
    }

    private void askAlways() {
        new AlertDialog.Builder(this).setTitle("Localização sempre")
                .setMessage("No ecrã seguinte escolhe \"Permitir sempre\". Só assim a navegação funciona se o telemóvel reiniciar sozinho.")
                .setPositiveButton("Continuar", (d, i) -> requestPermissions(new String[] {Manifest.permission.ACCESS_BACKGROUND_LOCATION}, 2))
                .setNegativeButton("Agora não", null).show();
    }

    // ---- rota ----

    private void plan() {
        route = null;
        problem = null;
        if (dest == null) { refresh(); return; }
        if (here == null) { // a rota e pedida logo que haja posicao
            calculating = true;
            refresh();
            return;
        }
        calculating = true;
        final Location from = asked = here;
        final int id = ++request;
        Router.route(here.getLatitude(), here.getLongitude(), -1, dest, highways.isChecked(), tolls.isChecked(), (r, e) -> {
            if (id != request || isDestroyed()) return;
            calculating = false;
            if (r == null && here.distanceTo(from) > 1000) { plan(); return; } // a posicao mudou entretanto
            route = r;
            if (e != null) problem = e + where(from);
            if (r != null && oneTouch && Hub.get(this).screen != null) { // da tempo para cancelar
                oneTouch = false;
                countdown = 5;
                main.postDelayed(count, 1000);
            }
            refresh();
        });
        refresh();
    }

    /** Uma posicao errada (emulador, GPS sem sinal) nota-se logo pela distancia. */
    private String where(Location from) {
        float[] d = new float[1];
        Location.distanceBetween(from.getLatitude(), from.getLongitude(), dest.lat, dest.lon, d);
        return d[0] < 300_000 ? "" : String.format(new Locale("pt", "PT"),
                "\nO GPS diz que estás a %.0f km do destino (%.2f; %.2f).", d[0] / 1000, from.getLatitude(), from.getLongitude());
    }

    private void begin(boolean simulate) {
        stopCountdown();
        if (route == null || Hub.get(this).engine.running()) return;
        NavService.pendingRoute = route;
        NavService.destination = dest;
        NavService.simulate = simulate;
        NavService.noHighways = highways.isChecked();
        NavService.noTolls = tolls.isChecked();
        startForegroundService(new Intent(this, NavService.class));
    }

    private void cancel() {
        stopCountdown();
        saving = null;
        if (Hub.get(this).engine.running()) startService(new Intent(this, NavService.class).setAction("stop"));
        request++;
        sharing++;
        dest = null;
        route = null;
        problem = null;
        calculating = false;
        search.setText("");
        refresh();
    }

    // ---- permissoes e posicao ----

    private boolean unrestricted() {
        return ((PowerManager) getSystemService(POWER_SERVICE)).isIgnoringBatteryOptimizations(getPackageName());
    }

    /** Sem isto, a poupanca de bateria pode parar a app com o ecra desligado. */
    @SuppressLint("BatteryLife") // app pessoal, fora da Play Store
    private void allowBackground() {
        try {
            startActivity(new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:" + getPackageName())));
        } catch (ActivityNotFoundException e) {
            startActivity(new Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS));
        }
    }

    private boolean has(String p) { return checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED; }

    private void askPermissions() {
        List<String> w = new ArrayList<>();
        w.add(Manifest.permission.ACCESS_FINE_LOCATION);
        w.add(Manifest.permission.ACCESS_COARSE_LOCATION);
        w.add(Manifest.permission.ANSWER_PHONE_CALLS);
        if (Build.VERSION.SDK_INT >= 31) { w.add(Manifest.permission.BLUETOOTH_SCAN); w.add(Manifest.permission.BLUETOOTH_CONNECT); }
        if (Build.VERSION.SDK_INT >= 33) w.add(Manifest.permission.POST_NOTIFICATIONS);
        w.removeIf(this::has);
        if (!w.isEmpty()) requestPermissions(w.toArray(new String[0]), 1);
    }

    @Override public void onRequestPermissionsResult(int c, String[] p, int[] r) {
        super.onRequestPermissionsResult(c, p, r);
        if (c == 2) { refresh(); return; }
        Hub.get(this).keepAlive(true);
        Hub.get(this).board.connect();
        locate();
        if (!has(Manifest.permission.ACCESS_FINE_LOCATION)) toast("Sem localização precisa não há navegação. Ativa-a nas definições da app.");
    }

    @SuppressLint("MissingPermission")
    private void locate() {
        if (!has(Manifest.permission.ACCESS_FINE_LOCATION)) return;
        LocationManager lm = (LocationManager) getSystemService(Context.LOCATION_SERVICE);
        for (String p : new String[] {LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER}) {
            if (!lm.getAllProviders().contains(p)) continue;
            Location l = lm.getLastKnownLocation(p);
            if (l != null && System.currentTimeMillis() - l.getTime() < 120_000 && (here == null || l.getTime() > here.getTime())) onLocationChanged(l);
            lm.requestLocationUpdates(p, 3000, 5, this);
        }
    }

    @Override public void onLocationChanged(Location l) {
        boolean first = here == null;
        here = l;
        if (dest == null || route != null) return;
        // sem rota: tenta outra vez quando a posicao aparece ou muda muito
        if (first || (problem != null && asked != null && l.distanceTo(asked) > 1000)) plan();
    }
    @Override public void onProviderEnabled(String p) {}
    @Override public void onProviderDisabled(String p) {}
    @SuppressWarnings("deprecation")
    @Override public void onStatusChanged(String p, int s, Bundle b) {}

    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); open(i); refresh(); }

    @Override protected void onResume() {
        super.onResume();
        Hub h = Hub.get(this);
        h.screen = this::refresh;
        h.keepAlive(true);
        h.remote.sync();
        // podem ter sido mudadas na pagina do iPhone
        if (highways.isChecked() != prefs.getBoolean("highways", false)) highways.toggle();
        if (tolls.isChecked() != prefs.getBoolean("tolls", false)) tolls.toggle();
        h.board.connect();
        locate();
        if (search.getText().length() < 3) showRecents();
        refresh();
    }

    @Override protected void onPause() {
        stopCountdown();
        Hub.get(this).screen = null;
        Hub.get(this).remote.sync();
        ((LocationManager) getSystemService(Context.LOCATION_SERVICE)).removeUpdates(this);
        super.onPause();
    }
}
