package pt.motonav;

import android.app.Application;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.bluetooth.BluetoothAdapter;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.net.http.HttpResponseCache;
import java.io.File;
import java.io.IOException;
import java.util.Calendar;
import java.util.HashSet;
import java.util.Set;

/** Junta as pecas: placa, navegacao, avisos do telemovel e ecra. */
public final class Hub extends Application implements BoardLink.Listener {
    BoardLink board;
    NavEngine engine;
    Remote remote;         // pagina para controlar a app a partir do iPhone
    PhoneListener phone;   // so existe com acesso as notificacoes
    LeanSensor lean;       // velocidade e inclinacao da mota
    NavService service;    // mantem a app a correr com o ecra desligado
    private boolean closed; // fechada na notificacao, ate a app voltar a ser aberta
    Runnable screen;       // atualiza o ecra da app, se estiver aberto

    private final Set<Network> wifi = new HashSet<>(); // redes Wi-Fi ligadas, para o icone da placa

    static Hub get(Context c) { return (Hub) c.getApplicationContext(); }

    @Override public void onCreate() {
        super.onCreate();
        try { // guarda o mapa ja descarregado, com os prazos que o servidor indica
            HttpResponseCache.install(new File(getCacheDir(), "http"), 60L << 20);
        } catch (IOException e) { /* sem cache em disco, o mapa funciona na mesma */ }
        board = new BoardLink(this, this);
        remote = new Remote(this);
        lean = new LeanSensor(this, d -> board.send(Packets.lean(d)),
                v -> { if (!engine.running()) board.send(Packets.speed(v)); }, this::refresh);
        engine = new NavEngine(new NavEngine.Out() {
            @Override public void send(byte[] p) { board.send(p); }
            @Override public void needRoute(double la, double lo, double course) {
                if (service != null) service.reroute(la, lo, course);
            }
            @Override public void needLimits(RouteModel r, double from) {
                Router.limits(r, from, (ok, e) -> engine.limitsLoaded(r, ok != null, System.currentTimeMillis()));
            }
            @Override public void needStreets(RouteModel r, double from, double to) {
                if (!board.ready()) { // so servem para a placa
                    engine.streetsLoaded(r, null, "à espera da placa", to, System.currentTimeMillis());
                    return;
                }
                Router.streets(r, from, to, (l, e) -> engine.streetsLoaded(r, l, e, to, System.currentTimeMillis()));
            }
        });
        // volta a ligar quando o Bluetooth do telemovel for ligado
        registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context c, Intent i) {
                if (i.getIntExtra(BluetoothAdapter.EXTRA_STATE, 0) == BluetoothAdapter.STATE_ON && !closed) board.connect();
            }
        }, new IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED));
        ((ConnectivityManager) getSystemService(CONNECTIVITY_SERVICE)).registerNetworkCallback(
                new NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI).build(),
                new ConnectivityManager.NetworkCallback() {
                    @Override public void onAvailable(Network n) { wifi.add(n); sendWifi(); }
                    @Override public void onLost(Network n) { wifi.remove(n); sendWifi(); }
                }, new Handler(Looper.getMainLooper()));
        board.connect();
    }

    private void sendWifi() { board.send(Packets.wifi(!wifi.isEmpty())); }

    /** Arranca o servico em primeiro plano. Fora da app, o Android pode nao deixar. */
    void keepAlive(boolean fromScreen) {
        if (fromScreen) closed = false;
        if (closed || (service != null && !fromScreen) || !board.allowed()) return;
        try {
            startForegroundService(new Intent(this, NavService.class));
        } catch (IllegalStateException e) { Log.w("MotoNav", e); } // fica para quando a app for aberta
    }

    void close() {
        closed = true;
        board.disconnect();
    }

    Places places() { return new Places(getSharedPreferences("app", MODE_PRIVATE)); }

    void sendFavorites() {
        Places p = places();
        board.send(Packets.favorites(p.get(Places.HOME) != null, p.get(Places.WORK) != null));
    }

    /** Casa ou trabalho, escolhido na placa. */
    private void go(int which) {
        Router.Place p = places().get(which == 0 ? Places.HOME : Places.WORK);
        if (p == null) { board.send(Packets.notice("Define primeiro a morada na app MotoNav")); return; }
        if (service == null) { board.send(Packets.notice("Abre a app MotoNav no telemóvel")); return; }
        service.go(p);
    }

    void refresh() { if (screen != null) screen.run(); }

    @Override public void onBoardStatus() {
        if (service != null) service.update();
        refresh();
    }

    @Override public void onBoardReady() {
        Calendar c = Calendar.getInstance();
        board.send(Packets.hello(c.get(Calendar.HOUR_OF_DAY), c.get(Calendar.MINUTE), c.get(Calendar.SECOND)));
        sendFavorites();
        sendWifi();
        remote.boardReady();
        engine.resend();
        keepAlive(false);
        if (phone != null) phone.resend();
    }

    @Override public void onBoardCommand(byte[] c) {
        if (c == null || c.length < 2) return;
        if (c[0] == 5) go(c[1]);
        if (c[0] == 6 && service != null) service.endNavigation(); // terminar, escolhido na placa
        if (phone == null) return;
        if (c[0] == 1) phone.answerCall(c[1] == 1);
        if (c[0] == 2) phone.mediaCommand(c[1]);
    }
}
