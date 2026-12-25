package pt.motonav;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.os.Handler;
import android.os.Looper;
import android.util.LruCache;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Imagens do mapa do OpenStreetMap. So pede o que esta no ecra; a cache em disco (ver Hub) respeita
 * os prazos do servidor. Regras: https://operations.osmfoundation.org/policies/tiles/
 */
final class Tiles {
    private static final String URL_BASE = "https://tile.openstreetmap.org/";
    private static final long RETRY_MS = 15_000;

    private final ExecutorService pool = Executors.newFixedThreadPool(2);
    private final Handler main = new Handler(Looper.getMainLooper());
    private final LruCache<Long, Bitmap> memory = new LruCache<Long, Bitmap>(32 << 20) {
        @Override protected int sizeOf(Long k, Bitmap b) { return b.getByteCount(); }
    };
    private final Set<Long> loading = new HashSet<>();
    private final Map<Long, Long> failed = new HashMap<>();
    private volatile Set<Long> wanted = new HashSet<>();
    private final Runnable changed;
    boolean offline; // o ultimo pedido falhou

    Tiles(Runnable changed) { this.changed = changed; }

    Bitmap get(int z, int x, int y) { return memory.get(MapCamera.Tile.key(z, x, y)); }

    /** Chamado no desenho, na thread principal, com os quadrados visiveis. */
    void want(List<MapCamera.Tile> tiles) {
        Set<Long> w = new HashSet<>();
        for (MapCamera.Tile t : tiles) w.add(t.key());
        wanted = w;
        long now = System.currentTimeMillis();
        for (MapCamera.Tile t : tiles) {
            final long k = t.key();
            Long f = failed.get(k);
            if (memory.get(k) != null || loading.contains(k) || (f != null && now - f < RETRY_MS)) continue;
            loading.add(k);
            final String url = URL_BASE + t.z + "/" + t.x + "/" + t.y + ".png";
            pool.execute(() -> {
                final boolean skip = !wanted.contains(k); // o mapa ja saiu dali
                final Bitmap b = skip ? null : load(url);
                main.post(() -> {
                    loading.remove(k);
                    if (b != null) {
                        memory.put(k, b);
                        failed.remove(k);
                        offline = false;
                    } else if (!skip) {
                        failed.put(k, System.currentTimeMillis());
                        offline = true;
                        main.postDelayed(changed, RETRY_MS + 100);
                    }
                    changed.run();
                });
            });
        }
    }

    private static Bitmap load(String url) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(url).openConnection();
            c.setConnectTimeout(8000);
            c.setReadTimeout(12000);
            c.setRequestProperty("User-Agent", Router.USER_AGENT);
            if (c.getResponseCode() != 200) return null;
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[8192];
            try (InputStream in = c.getInputStream()) {
                for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n);
            }
            return BitmapFactory.decodeByteArray(o.toByteArray(), 0, o.size());
        } catch (Exception e) {
            return null;
        } finally {
            if (c != null) c.disconnect();
        }
    }
}
