package pt.motonav;

import android.util.Log;
import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

/** Servidor HTTP minimo para a pagina de controlo. Um pedido por ligacao. */
final class RemoteServer {
    static final class Request {
        String method = "", path = "", query = "", code = "", body = "";
    }

    static final class Response {
        final int status;
        final String type;
        final byte[] body;

        Response(int s, String t, byte[] b) { status = s; type = t; body = b; }

        static Response json(int s, Object o) {
            return new Response(s, "application/json; charset=utf-8", o.toString().getBytes(StandardCharsets.UTF_8));
        }
    }

    interface Handler { Response handle(Request r) throws Exception; }
    interface Guard { boolean allows(Socket s); }

    private static final int MAX_HEAD = 8192, MAX_BODY = 8192;

    private final ServerSocket socket;
    private final Handler handler;
    private final Guard guard;
    private final ThreadPoolExecutor pool = new ThreadPoolExecutor(4, 4, 30, TimeUnit.SECONDS, new ArrayBlockingQueue<>(16));

    RemoteServer(int port, Guard g, Handler h) throws IOException {
        handler = h;
        guard = g;
        pool.allowCoreThreadTimeOut(true);
        socket = new ServerSocket();
        try {
            socket.setReuseAddress(true);
            socket.bind(new InetSocketAddress(port));
        } catch (IOException e) {
            socket.close();
            throw e;
        }
        Thread t = new Thread(this::accept, "remote");
        t.setDaemon(true);
        t.start();
    }

    int port() { return socket.getLocalPort(); }

    void close() {
        try { socket.close(); } catch (IOException e) { Log.w("MotoNav", e); }
        pool.shutdownNow();
    }

    private void accept() {
        while (!socket.isClosed()) {
            Socket s;
            try {
                s = socket.accept();
            } catch (IOException e) {
                if (socket.isClosed()) return;
                Log.w("MotoNav", e);
                try { Thread.sleep(500); } catch (InterruptedException x) { return; }
                continue;
            }
            try {
                pool.execute(() -> serve(s));
            } catch (RejectedExecutionException e) { quiet(s); } // pedidos a mais
        }
    }

    private static void quiet(Socket s) { try { s.close(); } catch (IOException e) { /* ja fechada */ } }

    private void serve(Socket s) {
        try (Socket c = s) {
            if (!guard.allows(c)) return;
            c.setSoTimeout(8000);
            Request r = read(new BufferedInputStream(c.getInputStream()));
            if (r == null) return;
            Response a;
            try {
                a = handler.handle(r);
            } catch (Exception e) {
                Log.w("MotoNav", e);
                a = Response.json(500, "{\"error\":\"A app MotoNav não conseguiu responder.\"}");
            }
            write(c.getOutputStream(), a, r.method.equals("HEAD"));
        } catch (IOException e) { Log.d("MotoNav", "pagina: " + e); } // o telemovel desligou-se a meio
    }

    /** null = pedido incompleto ou grande demais. */
    private static Request read(InputStream in) throws IOException {
        ByteArrayOutputStream head = new ByteArrayOutputStream();
        for (int b, end = 0; end < 4; ) {
            if ((b = in.read()) < 0 || head.size() >= MAX_HEAD) return null;
            head.write(b);
            end = b == (end % 2 == 0 ? '\r' : '\n') ? end + 1 : b == '\r' ? 1 : 0;
        }
        String[] lines = new String(head.toByteArray(), StandardCharsets.ISO_8859_1).split("\r\n");
        String[] first = lines[0].split(" ");
        if (first.length != 3) return null;
        Request r = new Request();
        r.method = first[0];
        int q = first[1].indexOf('?');
        r.path = q < 0 ? first[1] : first[1].substring(0, q);
        r.query = q < 0 ? "" : first[1].substring(q + 1);
        int length = 0;
        for (int i = 1; i < lines.length; i++) {
            int k = lines[i].indexOf(':');
            if (k < 0) continue;
            String name = lines[i].substring(0, k).trim(), value = lines[i].substring(k + 1).trim();
            if (name.equalsIgnoreCase("X-Code")) r.code = value;
            if (name.equalsIgnoreCase("Content-Length")) {
                try { length = Integer.parseInt(value); } catch (NumberFormatException e) { return null; }
            }
        }
        if (length < 0 || length > MAX_BODY) return null;
        byte[] body = new byte[length];
        for (int n = 0, k; n < length; n += k) if ((k = in.read(body, n, length - n)) < 0) return null;
        r.body = new String(body, StandardCharsets.UTF_8);
        return r;
    }

    private static void write(OutputStream out, Response a, boolean headOnly) throws IOException {
        String h = "HTTP/1.1 " + a.status + (a.status == 200 ? " OK" : " Error") + "\r\nContent-Type: " + a.type
                + "\r\nContent-Length: " + a.body.length
                + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY"
                + "\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n";
        out.write(h.getBytes(StandardCharsets.ISO_8859_1));
        if (!headOnly) out.write(a.body);
        out.flush();
    }
}
