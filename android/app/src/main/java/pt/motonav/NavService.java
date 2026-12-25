package pt.motonav;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.util.Log;
import java.util.Calendar;

/**
 * Mantem a app a correr com o ecra do telemovel desligado: a ligacao a placa,
 * a musica e os avisos, e tambem a navegacao quando ha uma rota.
 */
public final class NavService extends Service implements LocationListener {
    private static final int LOCATION = ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION;
    private static final int DEVICE = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE;
    private static final long FIX_WAIT = 45_000;
    private static final long FIX_HURRY = 8_000;           // depois disto, parte da ultima posicao conhecida
    private static final long LAST_MAX_AGE = 12 * 3600_000L;
    private static final int TRIES = 6;                    // pedidos de rota enquanto a rede nao acorda
    private static final long RETRY = 5_000;

    // definidos pela app antes de comecar a navegacao
    static RouteModel pendingRoute;
    static Router.Place destination;
    static boolean simulate, noHighways, noTolls;

    private final Handler main = new Handler(Looper.getMainLooper());
    private NavEngine.Fix fix;
    private LocationManager lm;
    private PowerManager.WakeLock wake;
    private WifiManager.WifiLock wifi; // sem isto o Wi-Fi pode adormecer com o telemovel bloqueado
    private int type;              // tipo de servico que o Android aceitou
    private String shown;          // texto da notificacao
    private Router.Place goal;     // escolhido na placa, a espera de posicao ou de rota
    private boolean waiting;       // a espera de posicao para calcular essa rota
    private int asked;             // ignora respostas de pedidos antigos
    private String problem = "";   // porque falhou o ultimo destino pedido
    private boolean warm;          // GPS ligado antes do tempo, com a pagina do iPhone aberta

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public void onCreate() {
        super.onCreate();
        lm = (LocationManager) getSystemService(Context.LOCATION_SERVICE);
        wake = ((PowerManager) getSystemService(Context.POWER_SERVICE)).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "MotoNav:placa");
        wake.setReferenceCounted(false);
        wifi = ((WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE))
                .createWifiLock(WifiManager.WIFI_MODE_FULL_HIGH_PERF, "MotoNav:placa");
        wifi.setReferenceCounted(false);
        ((NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE))
                .createNotificationChannel(new NotificationChannel("nav", "Navegação", NotificationManager.IMPORTANCE_LOW));
    }

    @Override public int onStartCommand(Intent i, int flags, int id) {
        String action = i == null ? null : i.getAction();
        if (!foreground()) { stopSelf(); return START_NOT_STICKY; }
        Hub h = Hub.get(this);
        h.service = this;
        if ("close".equals(action)) {
            endNavigation();
            h.close();
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf();
            return START_NOT_STICKY;
        }
        if ("stop".equals(action)) endNavigation();
        else if (pendingRoute != null) begin();
        update();
        return START_STICKY; // se o Android fechar a app, volta a liga-la a placa
    }

    // ---- primeiro plano ----

    /** O tipo "localizacao" so e aceite quando o servico arranca com a app aberta. */
    private boolean foreground() {
        if ((type & LOCATION) != 0) return true;
        shown = null;
        if (Build.VERSION.SDK_INT < 29) {
            type = LOCATION | DEVICE;
            startForeground(1, notification());
            return true;
        }
        for (int t : new int[] {LOCATION | DEVICE, DEVICE}) {
            if ((t & LOCATION) != 0 && !canLocate()) continue;
            if (t == type) return true;
            try {
                startForeground(1, notification(), t);
                type = t;
                return true;
            } catch (SecurityException | IllegalStateException e) { Log.w("MotoNav", e); }
        }
        return type != 0;
    }

    private boolean canLocate() {
        return checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED;
    }

    private Notification notification() {
        Hub h = Hub.get(this);
        boolean nav = h.engine.running();
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, NavService.class).setAction(nav ? "stop" : "close"),
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        return new Notification.Builder(this, "nav")
                .setSmallIcon(R.drawable.ic_nav)
                .setContentTitle(nav ? "Navegação ativa" : h.board.status())
                .setContentText(nav && destination != null ? destination.name : "")
                .setContentIntent(open)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .addAction(new Notification.Action.Builder(null, nav ? "Terminar" : "Fechar", stop).build())
                .build();
    }

    /** Acerta a notificacao e so mantem o processador acordado quando faz falta. */
    @SuppressLint("WakelockTimeout") // libertado quando a placa se desliga
    void update() {
        Hub h = Hub.get(this);
        boolean nav = h.engine.running();
        if (nav || goal != null || h.board.ready()) {
            wake.acquire();
            wifi.acquire();
        } else release();
        h.lean.run(h.board.ready());
        String s = nav ? "nav " + (destination == null ? "" : destination.name) : h.board.status();
        h.remote.sync();
        if (type == 0 || s.equals(shown)) return;
        shown = s;
        ((NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE)).notify(1, notification());
    }

    private void release() {
        if (wake.isHeld()) wake.release();
        if (wifi.isHeld()) wifi.release();
    }

    // ---- navegacao ----

    private void begin() {
        stopWaiting();
        goal = null;
        asked++;
        Hub.get(this).engine.start(pendingRoute, System.currentTimeMillis());
        pendingRoute = null;
        fix = null;
        listen(false);
        main.removeCallbacks(tick);
        main.post(tick);
    }

    void endNavigation() {
        main.removeCallbacks(tick);
        stopWaiting();
        goal = null;
        asked++;
        Hub h = Hub.get(this);
        if (h.engine.running()) h.engine.stop();
        relax();
        update();
        h.refresh();
    }

    @SuppressLint("MissingPermission")
    private void listen(boolean network) {
        lm.removeUpdates(this);
        if (!canLocate() || (simulate && !network)) return;
        for (String p : new String[] {LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER, "fused"})
            if ((network || p.equals(LocationManager.GPS_PROVIDER)) && lm.getAllProviders().contains(p))
                lm.requestLocationUpdates(p, 1000, 0, this, Looper.getMainLooper());
    }

    /** Deixa ligado so o GPS que ainda faz falta. */
    private void relax() {
        if (Hub.get(this).engine.running()) listen(false);
        else if (warm) listen(true);
        else lm.removeUpdates(this);
    }

    // ---- pagina do iPhone ----

    private final Runnable cool = () -> {
        warm = false;
        if (!waiting) relax();
    };

    /** Com a pagina aberta, vai procurando satelites para a rota arrancar depressa. */
    void warm() {
        main.removeCallbacks(cool);
        main.postDelayed(cool, 60_000);
        if (warm) return;
        warm = true;
        if (!waiting) relax();
    }

    boolean hasFix() { return fix != null && System.currentTimeMillis() - fix.timeMs < 6000; }
    boolean locates() { return canLocate() && (type & LOCATION) != 0; }
    boolean planning() { return goal != null; }
    String problem() { return problem; }
    String target() { return goal != null ? goal.name : Hub.get(this).engine.running() && destination != null ? destination.name : ""; }

    double[] near() {
        NavEngine.Fix f = last();
        return f == null ? null : new double[] {f.lat, f.lon};
    }

    /** A posicao mais recente que se conhece, por antiga que seja; null = nenhuma. */
    @SuppressLint("MissingPermission")
    private NavEngine.Fix last() {
        NavEngine.Fix best = simulate ? null : fix;
        if (canLocate()) for (String p : lm.getAllProviders()) {
            Location l = lm.getLastKnownLocation(p);
            if (l != null && (best == null || l.getTime() > best.timeMs)) {
                best = convert(l);
                best.timeMs = l.getTime();
            }
        }
        return best;
    }

    /** Termina a rota, ou desiste da que esta a ser calculada. */
    void cancel() {
        problem = "";
        endNavigation();
    }

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            Hub h = Hub.get(NavService.this);
            if (!h.engine.running()) return;
            long now = System.currentTimeMillis();
            if (simulate) fix = h.engine.simulate(now);
            Calendar c = Calendar.getInstance();
            boolean go = h.engine.tick(fix, now, c.get(Calendar.HOUR_OF_DAY) * 60 + c.get(Calendar.MINUTE));
            h.refresh();
            if (go) main.postDelayed(this, 1000); else endNavigation();
        }
    };

    void reroute(double la, double lo, double course) {
        final Router.Place to = destination;
        if (to == null) return;
        Router.route(la, lo, course, to, noHighways, noTolls, (r, e) -> {
            if (to == destination) Hub.get(this).engine.rerouted(r); // entretanto pode ter mudado o destino
        });
    }

    // ---- destino escolhido na placa ----

    private void notice(String text) {
        problem = text;
        Hub.get(this).board.send(Packets.notice(text));
    }

    private void stopWaiting() {
        waiting = false;
        main.removeCallbacks(noFix);
        main.removeCallbacks(hurry);
    }

    /** Muito tempo bloqueado e parado, o Android quase nao da posicoes. A mota ainda deve estar onde estava. */
    private final Runnable hurry = () -> {
        NavEngine.Fix f = last();
        if (!waiting || f == null || System.currentTimeMillis() - f.timeMs > LAST_MAX_AGE) return;
        f.speed = 0; // ja nao interessa para onde ia
        plan(f); // se afinal ja nao for ali, a rota e recalculada com a primeira posicao nova
    };

    private String asleep(String text) {
        boolean free = ((PowerManager) getSystemService(Context.POWER_SERVICE)).isIgnoringBatteryOptimizations(getPackageName());
        return free ? text : "Abre a app MotoNav e permite que funcione com o ecrã desligado";
    }

    private final Runnable noFix = () -> {
        waiting = false;
        goal = null;
        relax(); // se havia uma rota, continua
        update();
        notice(asleep("Sem posição. Abre a app MotoNav no telemóvel."));
    };

    /** Calcula a rota a partir da posicao atual e arranca, mesmo com o telemovel bloqueado. */
    void go(Router.Place p) {
        problem = "";
        if (!canLocate()) { notice("Falta a permissão de localização na app MotoNav"); return; }
        foreground(); // pode ter arrancado sem acesso a localizacao
        goal = p;
        asked++;
        update();
        stopWaiting();
        if (hasFix() && !(simulate && Hub.get(this).engine.running())) { plan(fix); return; }
        waiting = true;
        main.postDelayed(noFix, FIX_WAIT);
        main.postDelayed(hurry, FIX_HURRY);
        listen(true);
    }

    private void plan(NavEngine.Fix f) {
        stopWaiting();
        relax();
        plan(f, ++asked, 1);
    }

    private void plan(NavEngine.Fix f, int id, int attempt) {
        final Router.Place to = goal;
        SharedPreferences o = getSharedPreferences("app", MODE_PRIVATE);
        final boolean highways = o.getBoolean("highways", false), tolls = o.getBoolean("tolls", false);
        Router.route(f.lat, f.lon, f.speed > 2 ? f.course : -1, to, highways, tolls, (r, e) -> {
            if (id != asked) return;
            if (r == null && attempt < TRIES && Router.passing(e)) {
                main.postDelayed(() -> { if (id == asked) plan(f, id, attempt + 1); }, RETRY);
                return;
            }
            goal = null;
            if (r == null) { notice(Router.passing(e) ? asleep(e) : e); update(); return; }
            pendingRoute = r;
            destination = to;
            simulate = false;
            noHighways = highways;
            noTolls = tolls;
            begin();
            update();
        });
    }

    @Override public void onDestroy() {
        main.removeCallbacksAndMessages(null);
        lm.removeUpdates(this);
        release();
        Hub h = Hub.get(this);
        if (h.service == this) h.service = null;
        h.lean.run(false);
        h.remote.sync();
        if (h.engine.running()) h.engine.stop();
        super.onDestroy();
    }

    private static NavEngine.Fix convert(Location l) {
        NavEngine.Fix f = new NavEngine.Fix();
        f.lat = l.getLatitude();
        f.lon = l.getLongitude();
        f.accuracy = l.hasAccuracy() ? l.getAccuracy() : 20;
        f.speed = l.getSpeed();
        f.course = l.hasBearing() ? l.getBearing() : -1;
        f.timeMs = System.currentTimeMillis();
        return f;
    }

    @Override public void onLocationChanged(Location l) {
        NavEngine.Fix f = convert(l);
        if (!simulate || !Hub.get(this).engine.running()) fix = f;
        if (waiting) plan(f);
    }

    // obrigatorios em versoes antigas do Android
    @Override public void onProviderEnabled(String p) {}
    @Override public void onProviderDisabled(String p) {}
    @SuppressWarnings("deprecation")
    @Override public void onStatusChanged(String p, int s, Bundle b) {}
}
