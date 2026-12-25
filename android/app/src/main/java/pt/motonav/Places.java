package pt.motonav;

import android.content.SharedPreferences;
import java.util.ArrayList;
import java.util.List;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Casa, trabalho, favoritos e recentes, guardados no telemovel. */
final class Places {
    static final String HOME = "home", WORK = "work";
    private static final String FAVORITES = "favorites", RECENTS = "recents";

    private final SharedPreferences prefs;

    Places(SharedPreferences p) { prefs = p; }

    static boolean same(Router.Place a, Router.Place b) {
        return a.name.equals(b.name) && Math.abs(a.lat - b.lat) < 1e-4 && Math.abs(a.lon - b.lon) < 1e-4;
    }

    /** Casa ou trabalho; null se ainda nao foi definido. */
    Router.Place get(String key) {
        String s = prefs.getString(key, null);
        if (s == null) return null;
        try { return Router.Place.from(new JSONObject(s)); } catch (JSONException e) { return null; }
    }

    void set(String key, Router.Place p) {
        try { prefs.edit().putString(key, p.json().toString()).apply(); } catch (JSONException e) { throw new IllegalStateException(e); }
    }

    List<Router.Place> favorites() { return load(FAVORITES); }

    /** Os que ainda nao sao favoritos, para nao aparecerem repetidos na lista. */
    List<Router.Place> recents() {
        List<Router.Place> out = load(RECENTS);
        out.removeIf(this::isFavorite);
        return out;
    }

    boolean isFavorite(Router.Place p) { return favorites().stream().anyMatch(f -> same(f, p)); }

    void setFavorite(Router.Place p, boolean on) {
        List<Router.Place> l = favorites();
        l.removeIf(f -> same(f, p));
        if (on) l.add(p);
        save(FAVORITES, l);
    }

    void addRecent(Router.Place p) {
        List<Router.Place> l = load(RECENTS);
        l.removeIf(r -> same(r, p));
        l.add(0, p);
        save(RECENTS, l.subList(0, Math.min(12, l.size())));
    }

    void removeRecent(Router.Place p) {
        List<Router.Place> l = load(RECENTS);
        l.removeIf(r -> same(r, p));
        save(RECENTS, l);
    }

    private List<Router.Place> load(String key) {
        List<Router.Place> out = new ArrayList<>();
        try {
            JSONArray a = new JSONArray(prefs.getString(key, "[]"));
            for (int i = 0; i < a.length(); i++) out.add(Router.Place.from(a.getJSONObject(i)));
        } catch (JSONException e) { /* lista estragada: comeca de novo */ }
        return out;
    }

    private void save(String key, List<Router.Place> l) {
        JSONArray a = new JSONArray();
        try { for (Router.Place p : l) a.put(p.json()); } catch (JSONException e) { throw new IllegalStateException(e); }
        prefs.edit().putString(key, a.toString()).apply();
    }
}
