package pt.motonav;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.view.GestureDetector;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.View;
import java.util.List;

/** Mapa com a rota e a nossa posicao. Arrasta e aproxima com os dedos; "Centrar" volta ao normal. */
final class RouteView extends View {
    private static final String CREDIT = "© colaboradores do OpenStreetMap", CENTER = "Centrar";

    private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG), edge = new Paint(Paint.ANTI_ALIAS_FLAG),
            fill = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG), image = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final float d;
    private final MapCamera cam = new MapCamera();
    private final Tiles tiles = new Tiles(this::invalidate);
    private final RectF center = new RectF();
    private final GestureDetector drag;
    private final ScaleGestureDetector pinch;

    private RouteModel route;
    private double[] wx, wy;            // rota em coordenadas do mundo
    private double x0, y0, x1, y1;      // limites da rota
    private double s, heading, destLat, destLon;
    private boolean nav, manual;
    private NavState state = new NavState();

    RouteView(Context c) {
        super(c);
        d = getResources().getDisplayMetrics().density;
        cam.tilePx = 256 * Math.max(1, d * 0.7); // letras do mapa legiveis em ecras densos
        for (Paint p : new Paint[] {line, edge}) {
            p.setStyle(Paint.Style.STROKE);
            p.setStrokeCap(Paint.Cap.ROUND);
            p.setStrokeJoin(Paint.Join.ROUND);
        }
        line.setStrokeWidth(6 * d);
        line.setColor(0xFF1565FF);
        edge.setStrokeWidth(10 * d);
        edge.setColor(0xFFFFFFFF);

        drag = new GestureDetector(c, new GestureDetector.SimpleOnGestureListener() {
            @Override public boolean onDown(MotionEvent e) { return true; }
            @Override public boolean onScroll(MotionEvent a, MotionEvent b, float dx, float dy) {
                manual = true;
                cam.pan(dx, dy);
                invalidate();
                return true;
            }
            @Override public boolean onSingleTapUp(MotionEvent e) {
                if (manual && center.contains(e.getX(), e.getY())) { manual = false; invalidate(); }
                return true;
            }
        });
        pinch = new ScaleGestureDetector(c, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
            @Override public boolean onScale(ScaleGestureDetector g) {
                manual = true;
                cam.zoomAt(g.getScaleFactor(), g.getFocusX(), g.getFocusY());
                invalidate();
                return true;
            }
        });
    }

    /** Antes de iniciar: rota inteira, ou so o destino enquanto nao ha rota. */
    void preview(RouteModel r, double lat, double lon) {
        if (nav || lat != destLat || lon != destLon || r != route) manual = false;
        nav = false;
        destLat = lat;
        destLon = lon;
        set(r);
        s = 0;
        invalidate();
    }

    /** Em viagem: segue a nossa posicao. */
    void follow(RouteModel r, double pos, NavState st) {
        if (!nav) manual = false;
        nav = true;
        set(r);
        s = pos;
        heading = st.heading;
        state = st;
        invalidate();
    }

    private void set(RouteModel r) {
        if (r == route) return;
        route = r;
        if (r == null) return;
        int n = r.lat.length;
        wx = new double[n];
        wy = new double[n];
        x0 = y0 = 1;
        x1 = y1 = 0;
        for (int i = 0; i < n; i++) {
            wx[i] = MapCamera.worldX(r.lon[i]);
            wy[i] = MapCamera.worldY(r.lat[i]);
            x0 = Math.min(x0, wx[i]); x1 = Math.max(x1, wx[i]);
            y0 = Math.min(y0, wy[i]); y1 = Math.max(y1, wy[i]);
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    @Override public boolean onTouchEvent(MotionEvent e) {
        pinch.onTouchEvent(e);
        drag.onTouchEvent(e);
        return true;
    }

    @Override protected void onDraw(Canvas c) {
        cam.w = getWidth();
        cam.h = getHeight();
        if (cam.w == 0 || cam.h == 0) return;
        double[] me = route == null ? null : route.at(s);
        if (!manual) {
            if (route == null) {
                cam.x = MapCamera.worldX(destLon);
                cam.y = MapCamera.worldY(destLat);
                cam.zoomTo(13);
            } else if (nav) {
                cam.x = MapCamera.worldX(me[1]);
                cam.y = MapCamera.worldY(me[0]);
                cam.zoomTo(16);
            } else cam.fit(x0, y0, x1, y1);
        }
        c.save();
        c.clipRect(0, 0, cam.w, cam.h);
        drawTiles(c);
        if (route != null) {
            Path p = path();
            c.drawPath(p, edge);
            c.drawPath(p, line);
            int n = wx.length - 1;
            dot(c, cam.sx(wx[n]), cam.sy(wy[n]), 0xFFE53935);
            double mx = cam.sx(MapCamera.worldX(me[1])), my = cam.sy(MapCamera.worldY(me[0]));
            if (nav) arrow(c, mx, my); else dot(c, mx, my, 0xFF1565FF);
        } else dot(c, cam.sx(MapCamera.worldX(destLon)), cam.sy(MapCamera.worldY(destLat)), 0xFFE53935);

        if (nav && !state.noGps) speed(c);

        text.setTextSize(11 * d);
        float tw = text.measureText(CREDIT);
        box(c, cam.w - tw - 8 * d, cam.h - 18 * d, cam.w, cam.h, CREDIT, 0xD9FFFFFF, 0xFF222222, 0);
        if (tiles.offline) {
            String t = "Sem ligação ao mapa";
            text.setTextSize(13 * d);
            box(c, 8 * d, 8 * d, 24 * d + text.measureText(t), 36 * d, t, 0xE6101417, 0xFFFF8C00, 6 * d);
        }
        if (manual) {
            text.setTextSize(15 * d);
            center.set(cam.w - 32 * d - text.measureText(CENTER), 8 * d, cam.w - 8 * d, 56 * d);
            box(c, center.left, center.top, center.right, center.bottom, CENTER, 0xE6101417, 0xFFFFFFFF, 8 * d);
        }
        c.restore();
    }

    private void drawTiles(Canvas c) {
        List<MapCamera.Tile> visible = cam.visible();
        tiles.want(visible);
        for (MapCamera.Tile t : visible) {
            double n = 1 << t.z;
            Rect to = new Rect((int) Math.round(cam.sx(t.x / n)), (int) Math.round(cam.sy(t.y / n)),
                    (int) Math.round(cam.sx((t.x + 1) / n)), (int) Math.round(cam.sy((t.y + 1) / n)));
            // enquanto nao chega, usa um quadrado de zoom menor ja guardado
            for (int up = 0; up <= 5 && up < t.z; up++) {
                Bitmap b = tiles.get(t.z - up, t.x >> up, t.y >> up);
                if (b == null) continue;
                int part = b.getWidth() >> up, mask = (1 << up) - 1;
                int bx = (t.x & mask) * part, by = (t.y & mask) * part;
                c.drawBitmap(b, new Rect(bx, by, bx + part, by + part), to, image);
                break;
            }
        }
    }

    /** So a parte da rota perto do ecra: linhas enormes podem nao ser desenhadas. */
    private Path path() {
        Path p = new Path();
        double m = 40 * d;
        boolean open = false;
        double ax = cam.sx(wx[0]), ay = cam.sy(wy[0]);
        for (int i = 1; i < wx.length; i++) {
            double bx = cam.sx(wx[i]), by = cam.sy(wy[i]);
            boolean in = Math.max(ax, bx) > -m && Math.min(ax, bx) < cam.w + m && Math.max(ay, by) > -m && Math.min(ay, by) < cam.h + m;
            if (in) {
                if (!open) p.moveTo((float) ax, (float) ay);
                p.lineTo((float) bx, (float) by);
            }
            open = in;
            ax = bx;
            ay = by;
        }
        return p;
    }

    private void dot(Canvas c, double x, double y, int color) {
        fill.setColor(0xFFFFFFFF);
        c.drawCircle((float) x, (float) y, 10 * d, fill);
        fill.setColor(color);
        c.drawCircle((float) x, (float) y, 7 * d, fill);
    }

    private void arrow(Canvas c, double x, double y) {
        Path a = new Path();
        a.moveTo(0, -15 * d);
        a.lineTo(11 * d, 12 * d);
        a.lineTo(0, 6 * d);
        a.lineTo(-11 * d, 12 * d);
        a.close();
        c.save();
        c.translate((float) x, (float) y);
        fill.setColor(0xFFFFFFFF);
        c.drawCircle(0, 0, 21 * d, fill);
        c.rotate((float) heading);
        fill.setColor(0xFF1565FF);
        c.drawPath(a, fill);
        c.restore();
    }

    /** Velocidade e, se for conhecido, o limite da estrada. */
    private void speed(Canvas c) {
        float x = 40 * d, y = cam.h - 40 * d;
        boolean fast = state.speeding();
        text.setTextSize(24 * d);
        box(c, x - 32 * d, y - 32 * d, x + 32 * d, y + 32 * d, String.valueOf(Math.round(state.speedKmh)),
                fast ? 0xFFE5202B : 0xE6101417, 0xFFFFFFFF, 32 * d);
        if (state.limit <= 0) return;
        y -= 66 * d;
        fill.setColor(0xFFE5202B);
        c.drawCircle(x, y, 28 * d, fill);
        text.setTextSize((state.limit > 99 ? 19 : 23) * d);
        box(c, x - 21 * d, y - 21 * d, x + 21 * d, y + 21 * d, String.valueOf(state.limit), 0xFFFFFFFF, 0xFF000000, 21 * d);
    }

    private void box(Canvas c, float l, float t, float r, float b, String s, int back, int front, float round) {
        fill.setColor(back);
        c.drawRoundRect(l, t, r, b, round, round, fill);
        text.setColor(front);
        text.setTextAlign(Paint.Align.CENTER);
        c.drawText(s, (l + r) / 2, (t + b) / 2 - (text.ascent() + text.descent()) / 2, text);
    }
}
