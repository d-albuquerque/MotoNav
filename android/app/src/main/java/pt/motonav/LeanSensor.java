package pt.motonav;

import android.Manifest;
import android.annotation.SuppressLint;
import android.content.Context;
import android.content.pm.PackageManager;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.os.Bundle;
import android.os.Looper;
import android.os.SystemClock;
import java.util.Locale;
import java.util.function.IntConsumer;

/** Enquanto a placa esta ligada, com ou sem rota: velocidade do GPS e inclinacao (LeanMeter). */
final class LeanSensor implements SensorEventListener, LocationListener {
    private static final long TRIP_GAP = 10 * 60; // segundos desligada ate contar como viagem nova
    private static final int PERIOD = 10_000;     // microssegundos entre leituras: muitas, para a media abafar a vibracao

    private final Context app;
    private final SensorManager sensors;
    private final LocationManager lm;
    private final Runnable changed;
    private final IntConsumer speed;              // km/h; -1 = parada
    private final LeanMeter meter;
    private boolean on, fixed, moving;
    private double stoppedAt = -1e9;
    private double clock = -1; // hora do ultimo sensor: ha telemoveis em que nao e a do sistema

    LeanSensor(Context app, LeanMeter.Out out, IntConsumer speed, Runnable changed) {
        this.app = app;
        this.changed = changed;
        this.speed = speed;
        meter = new LeanMeter(out);
        sensors = (SensorManager) app.getSystemService(Context.SENSOR_SERVICE);
        lm = (LocationManager) app.getSystemService(Context.LOCATION_SERVICE);
    }

    private static double now() { return SystemClock.elapsedRealtimeNanos() / 1e9; }

    @SuppressLint("MissingPermission")
    void run(boolean want) {
        Sensor gyro = sensors.getDefaultSensor(Sensor.TYPE_GYROSCOPE), acc = sensors.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
        if (app.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED
                || !lm.getAllProviders().contains(LocationManager.GPS_PROVIDER)) want = false;
        if (want == on) return;
        on = want;
        if (on) {
            if (now() - stoppedAt > TRIP_GAP) meter.reset();
            fixed = moving = false;
            if (gyro != null && acc != null) {
                sensors.registerListener(this, acc, PERIOD);
                sensors.registerListener(this, gyro, PERIOD);
            }
            lm.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000, 0, this, Looper.getMainLooper());
        } else {
            stoppedAt = now();
            sensors.unregisterListener(this);
            lm.removeUpdates(this);
        }
    }

    /** Para mostrar na app. */
    String status() {
        if (sensors.getDefaultSensor(Sensor.TYPE_GYROSCOPE) == null) return "Inclinação: este telemóvel não tem giroscópio";
        if (!on) return "Inclinação: desligada";
        if (!fixed) return "Inclinação: à espera do GPS";
        if (!meter.ready()) return "Inclinação: fica pronta ao fim de 10 s a andar";
        return String.format(Locale.ROOT, "Inclinação: %.0f°", Math.abs(meter.degrees()))
                + (meter.max() > 0 ? String.format(Locale.ROOT, " (máxima %.0f°)", meter.max()) : "");
    }

    @Override public void onSensorChanged(SensorEvent e) {
        double t = e.timestamp / 1e9;
        if (e.sensor.getType() == Sensor.TYPE_GYROSCOPE) meter.gyro(e.values[0], e.values[1], e.values[2], t);
        else meter.accel(e.values[0], e.values[1], e.values[2], t);
        clock = t;
    }

    @Override public void onLocationChanged(Location l) {
        if (!l.hasSpeed()) return;
        fixed = true;
        if (clock >= 0) meter.speed(l.getSpeed(), clock);
        int kmh = (int) Math.round(l.getSpeed() * 3.6);
        boolean was = moving;
        moving = kmh >= (was ? 3 : 5); // parada, o GPS oscila entre 0 e 2
        if (moving || was) speed.accept(moving ? kmh : -1);
        changed.run();
    }

    @Override public void onAccuracyChanged(Sensor s, int accuracy) {}
    // obrigatorios em versoes antigas do Android
    @Override public void onProviderEnabled(String p) {}
    @Override public void onProviderDisabled(String p) {}
    @SuppressWarnings("deprecation")
    @Override public void onStatusChanged(String p, int s, Bundle b) {}
}
