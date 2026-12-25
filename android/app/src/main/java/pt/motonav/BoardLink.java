package pt.motonav;

import android.Manifest;
import android.annotation.SuppressLint;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;
import android.util.Log;
import java.util.ArrayDeque;
import java.util.Collections;
import java.util.Iterator;
import java.util.UUID;

/** Ligacao Bluetooth a placa. Todo o estado e tratado na thread principal. */
@SuppressLint("MissingPermission") // confirmada em allowed()
final class BoardLink {
    private static final UUID SVC = UUID.fromString("7A1E0001-5C0B-4E6F-9B52-4D4F544F4E56");
    private static final UUID RX = UUID.fromString("7A1E0002-5C0B-4E6F-9B52-4D4F544F4E56");
    private static final UUID TX = UUID.fromString("7A1E0003-5C0B-4E6F-9B52-4D4F544F4E56");
    private static final UUID CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private static final String TAG = "MotoNavBLE";

    interface Listener {
        void onBoardReady();
        void onBoardCommand(byte[] c);
        void onBoardStatus();
    }

    private final Context ctx;
    private final Listener listener;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final SharedPreferences prefs;
    private final ArrayDeque<byte[]> queue = new ArrayDeque<>();
    // so seguem quando nao ha nada mais urgente
    private final ArrayDeque<byte[]> photo = new ArrayDeque<>(), streets = new ArrayDeque<>(), cover = new ArrayDeque<>();
    private BluetoothGatt gatt;
    private BluetoothGattCharacteristic rx;
    private BluetoothLeScanner scanner;
    private byte[] inFlight;
    private int failures;
    private boolean ready;
    private String status = "Placa desligada";

    BoardLink(Context c, Listener l) {
        ctx = c;
        listener = l;
        prefs = c.getSharedPreferences("board", Context.MODE_PRIVATE);
    }

    boolean ready() { return ready; }
    String status() { return status; }

    private void status(String s) {
        status = s;
        listener.onBoardStatus();
    }

    boolean allowed() {
        if (Build.VERSION.SDK_INT < 31) return ctx.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED;
        return ctx.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED
                && ctx.checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED;
    }

    private BluetoothAdapter adapter() {
        BluetoothManager m = (BluetoothManager) ctx.getSystemService(Context.BLUETOOTH_SERVICE);
        return m == null ? null : m.getAdapter();
    }

    /** Pode ser chamado as vezes que for preciso. */
    void connect() {
        if (gatt != null || scanner != null) return;
        if (!allowed()) { status("Falta a permissão de Bluetooth"); return; }
        BluetoothAdapter a = adapter();
        if (a == null || !a.isEnabled()) { status("Bluetooth desligado"); return; }
        String saved = prefs.getString("address", null);
        if (saved != null) {
            status("À espera da placa");
            open(a.getRemoteDevice(saved), true); // liga-se assim que ela aparecer
        } else {
            scan(a);
        }
    }

    /** Desliga ate connect() voltar a ser chamado. */
    void disconnect() {
        stopScan();
        close();
        status("Placa desligada");
    }

    /** Esquece a placa guardada e procura de novo. */
    void searchAgain() {
        stopScan();
        close();
        prefs.edit().remove("address").apply();
        connect();
    }

    private void scan(BluetoothAdapter a) {
        scanner = a.getBluetoothLeScanner();
        if (scanner == null) return;
        status("À procura da placa");
        scanner.startScan(Collections.singletonList(new ScanFilter.Builder().setServiceUuid(new ParcelUuid(SVC)).build()),
                new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scanCb);
        main.postDelayed(scanTimeout, 30_000);
    }

    private final Runnable scanTimeout = () -> {
        stopScan();
        status("Não encontrei a placa. Está ligada, e desligada do outro telemóvel?");
    };

    private void stopScan() {
        main.removeCallbacks(scanTimeout);
        if (scanner == null) return;
        try { scanner.stopScan(scanCb); } catch (IllegalStateException e) { Log.w(TAG, e); }
        scanner = null;
    }

    private final ScanCallback scanCb = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult r) {
            main.post(() -> {
                if (scanner == null || gatt != null) return;
                stopScan();
                open(r.getDevice(), false);
            });
        }
        @Override public void onScanFailed(int code) {
            main.post(() -> { stopScan(); status("A procura falhou (" + code + ")"); });
        }
    };

    private void open(BluetoothDevice d, boolean auto) {
        if (!auto) status("A ligar à placa");
        gatt = d.connectGatt(ctx, auto, cb, BluetoothDevice.TRANSPORT_LE);
    }

    private void close() {
        ready = false;
        rx = null;
        inFlight = null;
        queue.clear();
        photo.clear();
        streets.clear();
        cover.clear();
        if (gatt != null) { gatt.disconnect(); gatt.close(); gatt = null; }
    }

    // ---- envio ----

    void send(byte[] p) {
        if (!ready) return;
        // um estado, musica ou velocidade nova substitui o que ainda esteja a espera
        if (p[0] == Packets.STATE || p[0] == Packets.MEDIA || p[0] == Packets.SPEED)
            for (Iterator<byte[]> i = queue.iterator(); i.hasNext(); ) if (i.next()[0] == p[0]) i.remove();
        if (p[0] == Packets.STREETS && p[3] == 0) streets.clear(); // ha um conjunto mais recente
        if (p[0] == Packets.COVER && p[2] == 0) cover.clear();
        if (p[0] == Packets.ALERT) photo.clear(); // era de um aviso anterior
        ArrayDeque<byte[]> q = queue;
        if (p[0] == Packets.STREETS) q = streets;
        if (p[0] == Packets.PHOTO) q = photo;
        if (p[0] == Packets.COVER && p[3] != 0) q = cover;
        q.add(p);
        pump();
    }

    private void pump() {
        if (inFlight != null || rx == null || gatt == null) return;
        inFlight = !queue.isEmpty() ? queue.poll() : !photo.isEmpty() ? photo.poll() : !streets.isEmpty() ? streets.poll() : cover.poll();
        if (inFlight == null) return;
        write(inFlight);
    }

    @SuppressWarnings("deprecation")
    private void write(byte[] p) {
        boolean ok;
        if (Build.VERSION.SDK_INT >= 33) {
            ok = gatt.writeCharacteristic(rx, p, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == 0;
        } else {
            rx.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT);
            rx.setValue(p);
            ok = gatt.writeCharacteristic(rx);
        }
        if (!ok) retryLater();
    }

    /** Durante o emparelhamento as escritas falham: repete o mesmo pacote. */
    private void retryLater() {
        final byte[] p = inFlight;
        if (++failures > 30) { inFlight = null; failures = 0; pump(); return; }
        main.postDelayed(() -> { if (p != null && p == inFlight && gatt != null && rx != null) write(p); }, 700);
    }

    // ---- respostas do sistema (chegam noutra thread) ----

    private final BluetoothGattCallback cb = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(BluetoothGatt g, int st, int state) {
            main.post(() -> {
                if (g != gatt) return;
                if (state == BluetoothProfile.STATE_CONNECTED) {
                    prefs.edit().putString("address", g.getDevice().getAddress()).apply();
                    status("A preparar a placa");
                    if (g.getDevice().getBondState() == BluetoothDevice.BOND_NONE) g.getDevice().createBond();
                    if (!g.requestMtu(247)) g.discoverServices();
                } else if (state == BluetoothProfile.STATE_DISCONNECTED) {
                    close();
                    status("Placa desligada");
                    main.postDelayed(BoardLink.this::connect, 1500);
                }
            });
        }

        @Override public void onMtuChanged(BluetoothGatt g, int mtu, int st) {
            main.post(() -> { if (g == gatt) g.discoverServices(); });
        }

        @Override public void onServicesDiscovered(BluetoothGatt g, int st) {
            main.post(() -> {
                if (g != gatt) return;
                BluetoothGattService s = g.getService(SVC);
                rx = s == null ? null : s.getCharacteristic(RX);
                BluetoothGattCharacteristic tx = s == null ? null : s.getCharacteristic(TX);
                if (rx == null || tx == null) {
                    status("A placa tem um programa antigo. Carrega o MotoGPS.ino novo e desemparelha a MotoNav.");
                    return;
                }
                g.setCharacteristicNotification(tx, true);
                BluetoothGattDescriptor d = tx.getDescriptor(CCCD);
                if (d == null || !enable(g, d)) nowReady();
            });
        }

        @Override public void onDescriptorWrite(BluetoothGatt g, BluetoothGattDescriptor d, int st) {
            main.post(() -> { if (g == gatt && !ready) nowReady(); });
        }

        @Override public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int st) {
            main.post(() -> {
                if (g != gatt || inFlight == null) return;
                if (st != BluetoothGatt.GATT_SUCCESS) { Log.w(TAG, "escrita: " + st); retryLater(); return; }
                failures = 0;
                inFlight = null;
                pump();
            });
        }

        @Override public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic c, byte[] v) {
            main.post(() -> listener.onBoardCommand(v));
        }

        @SuppressWarnings("deprecation")
        @Override public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic c) {
            if (Build.VERSION.SDK_INT >= 33) return; // ja tratado acima
            byte[] v = c.getValue().clone();
            main.post(() -> listener.onBoardCommand(v));
        }
    };

    @SuppressWarnings("deprecation")
    private static boolean enable(BluetoothGatt g, BluetoothGattDescriptor d) {
        if (Build.VERSION.SDK_INT >= 33) return g.writeDescriptor(d, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) == 0;
        d.setValue(BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
        return g.writeDescriptor(d);
    }

    private void nowReady() {
        ready = true;
        failures = 0;
        status("Placa ligada");
        listener.onBoardReady();
    }
}
