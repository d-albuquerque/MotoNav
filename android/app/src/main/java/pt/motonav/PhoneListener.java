package pt.motonav;

import android.app.Notification;
import android.app.PendingIntent;
import android.app.Person;
import android.content.ComponentName;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.Icon;
import android.media.AudioManager;
import android.media.MediaMetadata;
import android.media.session.MediaController;
import android.media.session.MediaSessionManager;
import android.media.session.PlaybackState;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Parcelable;
import android.os.SystemClock;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;
import android.telecom.TelecomManager;
import android.util.Log;
import java.io.ByteArrayOutputStream;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/** Chamadas, mensagens e musica do telemovel para a placa. */
public final class PhoneListener extends NotificationListenerService {
    private static final String TAG = "MotoNavPhone";
    private final Handler main = new Handler(Looper.getMainLooper());
    private StatusBarNotification call;
    private boolean callPhoto; // a foto de quem liga ja foi enviada
    private int photoId;
    private String lastMessage = "";
    private MediaController player;
    private MediaSessionManager sessions;
    private Integer coverSent; // resumo da ultima capa enviada; 0 = sem capa
    private int coverId;

    private Hub hub() { return Hub.get(this); }

    @Override public void onListenerConnected() {
        main.post(() -> {
            hub().phone = this;
            hub().board.connect();
            hub().keepAlive(false);
            sessions = (MediaSessionManager) getSystemService(Context.MEDIA_SESSION_SERVICE);
            ComponentName me = new ComponentName(this, PhoneListener.class);
            try {
                sessions.removeOnActiveSessionsChangedListener(onSessions);
                sessions.addOnActiveSessionsChangedListener(onSessions, me, main);
                pick(sessions.getActiveSessions(me));
            } catch (SecurityException e) { Log.w(TAG, e); }
            hub().refresh();
        });
    }

    @Override public void onListenerDisconnected() {
        main.post(() -> {
            if (hub().phone == this) hub().phone = null;
            if (sessions != null) sessions.removeOnActiveSessionsChangedListener(onSessions);
            if (player != null) player.unregisterCallback(mediaCb);
            player = null;
            hub().refresh();
        });
    }

    void resend() {
        coverSent = null; // a placa pode ter reiniciado
        sendMedia();
    }

    // ---- avisos ----

    private static String text(Bundle b, String key) {
        CharSequence c = b.getCharSequence(key);
        return c == null ? "" : c.toString();
    }

    private String appName(String pkg) {
        try {
            PackageManager pm = getPackageManager();
            return pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0)).toString();
        } catch (PackageManager.NameNotFoundException e) { return ""; }
    }

    @Override public void onNotificationPosted(StatusBarNotification n) { main.post(() -> posted(n)); }
    @Override public void onNotificationRemoved(StatusBarNotification n) { main.post(() -> {
        if (call != null && call.getKey().equals(n.getKey())) endCall();
    }); }

    private void endCall() {
        call = null;
        hub().board.send(Packets.alert(0, false, false, "", "", ""));
    }

    private void posted(StatusBarNotification sbn) {
        Notification n = sbn.getNotification();
        if (n == null || sbn.getPackageName().equals(getPackageName())) return;
        Bundle x = n.extras;
        String title = text(x, Notification.EXTRA_TITLE), body = text(x, Notification.EXTRA_TEXT);
        String cat = n.category == null ? "" : n.category;

        if (cat.equals(Notification.CATEGORY_CALL)) {
            int type = x.getInt("android.callType", 0); // 1 = a entrar, 2 = em curso (Android 12+)
            AudioManager am = (AudioManager) getSystemService(Context.AUDIO_SERVICE);
            boolean incoming = type == 1 || (type == 0 && am.getMode() == AudioManager.MODE_RINGTONE);
            if (incoming) {
                boolean again = call != null && call.getKey().equals(sbn.getKey());
                call = sbn;
                if (!again) hub().board.send(Packets.alert(Packets.CALL, true, true, appName(sbn.getPackageName()), title, ""));
                if (!again || !callPhoto) callPhoto = sendPhoto(n); // as vezes a foto so chega numa atualizacao
            } else if (call != null && call.getKey().equals(sbn.getKey())) {
                endCall(); // atendida no telemovel
            }
            return;
        }
        if (System.currentTimeMillis() - sbn.getPostTime() > 10_000) return; // antiga
        if ((n.flags & Notification.FLAG_GROUP_SUMMARY) != 0) return;
        if (cat.equals("missed_call")) {
            hub().board.send(Packets.alert(Packets.MISSED, false, false, "Chamada perdida", body.isEmpty() ? title : body, ""));
            sendPhoto(n);
        } else if (cat.equals(Notification.CATEGORY_MESSAGE)) {
            String key = sbn.getKey() + "|" + title + "|" + body;
            if (key.equals(lastMessage) || body.isEmpty()) return; // a mesma, so atualizada
            lastMessage = key;
            hub().board.send(Packets.alert(Packets.MESSAGE, false, false, appName(sbn.getPackageName()), title, body));
            sendPhoto(n);
        }
    }

    // ---- foto de quem liga ou escreve ----

    private boolean sendPhoto(Notification n) {
        if (!hub().board.ready()) return false;
        Bitmap b = null;
        for (Icon i : new Icon[] {personIcon(n), n.getLargeIcon()}) {
            try {
                if (b == null) b = bitmap(i);
            } catch (RuntimeException e) { Log.w(TAG, "foto", e); } // sem acesso a imagem
        }
        if (b == null) return false;
        photoId = (photoId + 1) & 0xFF;
        try {
            byte[] c = Cover.encode(pixels(b, Cover.PHOTO), Cover.PHOTO);
            for (byte[] p : Packets.image(Packets.PHOTO, photoId, c)) hub().board.send(p);
            return true;
        } catch (RuntimeException e) { Log.w(TAG, "foto", e); return false; }
    }

    /** A pessoa indicada na chamada, ou quem escreveu a ultima mensagem (tambem em grupos). */
    @SuppressWarnings("deprecation")
    private static Icon personIcon(Notification n) {
        if (Build.VERSION.SDK_INT < 28) return null;
        try {
            Person p = n.extras.getParcelable("android.callPerson");
            Parcelable[] ms = n.extras.getParcelableArray(Notification.EXTRA_MESSAGES);
            if (p == null && ms != null && ms.length > 0) p = ((Bundle) ms[ms.length - 1]).getParcelable("sender_person");
            return p == null ? null : p.getIcon();
        } catch (RuntimeException e) { return null; }
    }

    // ---- atender / rejeitar ----

    @SuppressWarnings("deprecation") // continua a ser a forma de o fazer sem ser a app de telefone
    void answerCall(boolean accept) {
        if (call == null) return;
        TelecomManager t = (TelecomManager) getSystemService(Context.TELECOM_SERVICE);
        String pkg = call.getPackageName();
        boolean phoneApp = pkg.equals(t.getDefaultDialerPackage()) || pkg.contains("telecom") || pkg.contains("incallui") || pkg.contains("dialer");
        if (phoneApp) {
            try {
                if (accept) { t.acceptRingingCall(); return; }
                if (Build.VERSION.SDK_INT >= 28 && t.endCall()) return;
            } catch (SecurityException e) { Log.w(TAG, e); }
        }
        PendingIntent p = action(accept);
        try {
            if (p != null) p.send();
        } catch (PendingIntent.CanceledException e) { Log.w(TAG, e); }
    }

    /** Botao "atender"/"recusar" da propria notificacao (WhatsApp, etc.). */
    @SuppressWarnings("deprecation")
    private PendingIntent action(boolean accept) {
        Notification n = call.getNotification();
        PendingIntent p = n.extras.getParcelable(accept ? "android.answerIntent" : "android.declineIntent");
        if (p != null || n.actions == null) return p;
        String[] yes = {"atender", "aceitar", "responder", "answer", "accept"}, no = {"recusar", "rejeitar", "ignorar", "decline", "reject", "dismiss"};
        for (Notification.Action a : n.actions) {
            String s = a.title == null ? "" : a.title.toString().toLowerCase(Locale.ROOT);
            for (String w : accept ? yes : no) if (s.contains(w)) return a.actionIntent;
        }
        return null;
    }

    // ---- musica ----

    private final MediaSessionManager.OnActiveSessionsChangedListener onSessions = this::pick;

    private void pick(List<MediaController> list) {
        MediaController best = null;
        if (list != null) for (MediaController c : list) {
            PlaybackState s = c.getPlaybackState();
            if (best == null || (s != null && s.getState() == PlaybackState.STATE_PLAYING)) best = c;
            if (s != null && s.getState() == PlaybackState.STATE_PLAYING) break;
        }
        if (player != null) player.unregisterCallback(mediaCb);
        player = best;
        if (player != null) player.registerCallback(mediaCb, main);
        sendMedia();
    }

    private final MediaController.Callback mediaCb = new MediaController.Callback() {
        @Override public void onPlaybackStateChanged(PlaybackState s) { later(); }
        @Override public void onMetadataChanged(MediaMetadata m) { later(); }
        @Override public void onSessionDestroyed() { pick(null); }
    };

    // varias alteracoes seguidas contam como uma
    private final Runnable sendNow = this::sendMedia;
    private void later() {
        main.removeCallbacks(sendNow);
        main.postDelayed(sendNow, 200);
    }

    private void sendMedia() {
        MediaMetadata m = player == null ? null : player.getMetadata();
        PlaybackState s = player == null ? null : player.getPlaybackState();
        if (m == null) { hub().board.send(Packets.media(false, false, -1, 0, 0, "", "", "")); sendCover(null); return; }
        boolean playing = s != null && s.getState() == PlaybackState.STATE_PLAYING;
        double pos = 0;
        if (s != null) {
            pos = s.getPosition();
            if (playing && s.getLastPositionUpdateTime() > 0) pos += (SystemClock.elapsedRealtime() - s.getLastPositionUpdateTime()) * s.getPlaybackSpeed();
        }
        String artist = m.getString(MediaMetadata.METADATA_KEY_ARTIST);
        if (artist == null) artist = m.getString(MediaMetadata.METADATA_KEY_ALBUM_ARTIST);
        AudioManager am = (AudioManager) getSystemService(Context.AUDIO_SERVICE);
        int vol = 100 * am.getStreamVolume(AudioManager.STREAM_MUSIC) / Math.max(1, am.getStreamMaxVolume(AudioManager.STREAM_MUSIC));
        hub().board.send(Packets.media(true, playing, vol, Math.max(0, m.getLong(MediaMetadata.METADATA_KEY_DURATION)) / 1000.0,
                Math.max(0, pos) / 1000.0, appName(player.getPackageName()), m.getString(MediaMetadata.METADATA_KEY_TITLE), artist));
        sendCover(m);
    }

    // ---- capa do album ----

    private void sendCover(MediaMetadata m) {
        if (!hub().board.ready()) return;
        int[] px = null;
        try {
            Bitmap b = m == null ? null : artwork(m);
            if (b != null) px = pixels(b, Cover.SIZE);
        } catch (RuntimeException e) { Log.w(TAG, "capa", e); } // imagem estranha: fica sem capa
        int sum = px == null ? 0 : Arrays.hashCode(px);
        if (coverSent != null && coverSent == sum) return;
        coverSent = sum;
        coverId = (coverId + 1) & 0xFF;
        for (byte[] p : Packets.image(Packets.COVER, coverId, null)) hub().board.send(p); // tira a anterior
        if (px == null) return;
        for (byte[] p : Packets.image(Packets.COVER, coverId, jpeg(px, Cover.SIZE))) hub().board.send(p);
    }

    private Bitmap artwork(MediaMetadata m) {
        for (String k : new String[] {MediaMetadata.METADATA_KEY_ALBUM_ART, MediaMetadata.METADATA_KEY_ART, MediaMetadata.METADATA_KEY_DISPLAY_ICON}) {
            Bitmap b = m.getBitmap(k);
            if (b != null) return b;
        }
        // alguns leitores so poem a capa na notificacao
        for (StatusBarNotification n : getActiveNotifications()) {
            if (!n.getPackageName().equals(player.getPackageName())) continue;
            if (!n.getNotification().extras.containsKey(Notification.EXTRA_MEDIA_SESSION)) continue;
            Bitmap b = bitmap(n.getNotification().getLargeIcon());
            if (b != null) return b;
        }
        return null;
    }

    private Bitmap bitmap(Icon i) {
        Drawable d = i == null ? null : i.loadDrawable(this);
        if (d == null) return null;
        if (d instanceof BitmapDrawable) return ((BitmapDrawable) d).getBitmap();
        Bitmap b = Bitmap.createBitmap(192, 192, Bitmap.Config.ARGB_8888);
        d.setBounds(0, 0, 192, 192);
        d.draw(new Canvas(b));
        return b;
    }

    /** Com a melhor qualidade que caiba em 26 KB, para nao demorar demasiado por Bluetooth. */
    private static byte[] jpeg(int[] px, int size) {
        Bitmap b = Bitmap.createBitmap(px, size, size, Bitmap.Config.ARGB_8888);
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        for (int q = 88; q >= 40; q -= 8) {
            o.reset();
            b.compress(Bitmap.CompressFormat.JPEG, q, o);
            if (o.size() <= 26_000) break;
        }
        return o.toByteArray();
    }

    /** Quadrado central, reduzido ao tamanho da placa. */
    private static int[] pixels(Bitmap b, int size) {
        if (b.getConfig() != Bitmap.Config.ARGB_8888) b = b.copy(Bitmap.Config.ARGB_8888, false);
        int side = Math.min(b.getWidth(), b.getHeight());
        b = Bitmap.createBitmap(b, (b.getWidth() - side) / 2, (b.getHeight() - side) / 2, side, side);
        while (side >= size * 2) { // aos meios, para nao perder detalhe
            side /= 2;
            b = Bitmap.createScaledBitmap(b, side, side, true);
        }
        b = Bitmap.createScaledBitmap(b, size, size, true);
        int[] px = new int[size * size];
        b.getPixels(px, 0, size, 0, 0, size, size);
        for (int i = 0; i < px.length; i++) { // partes transparentes sobre preto, como o ecra da placa
            int c = px[i], a = c >>> 24;
            if (a < 255) px[i] = 0xFF000000 | ((c >> 16 & 255) * a / 255) << 16 | ((c >> 8 & 255) * a / 255) << 8 | (c & 255) * a / 255;
        }
        return px;
    }

    void mediaCommand(int c) {
        if (c >= 3) {
            ((AudioManager) getSystemService(Context.AUDIO_SERVICE)).adjustStreamVolume(AudioManager.STREAM_MUSIC,
                    c == 3 ? AudioManager.ADJUST_RAISE : AudioManager.ADJUST_LOWER, 0);
            return;
        }
        if (player == null) return;
        MediaController.TransportControls t = player.getTransportControls();
        PlaybackState s = player.getPlaybackState();
        if (c == 1) t.skipToNext();
        else if (c == 2) t.skipToPrevious();
        else if (s != null && s.getState() == PlaybackState.STATE_PLAYING) t.pause();
        else t.play();
    }
}
