package pt.motonav;

/** O que a placa mostra em cada segundo. */
final class NavState {
    static final int STRAIGHT = 0, TURN = 1, ROUNDABOUT = 2, UTURN = 3, ARRIVE = 4;

    boolean active, rerouting, arrived, onRoute, noGps;
    int limit; // km/h, 0 = desconhecido
    int kind, exit, etaMinutes = -1, routeId, frame;
    double angle, distance, remaining, remainingTime, progress, speedKmh, heading, x, y;

    static final int LIMIT_MARGIN = 3; // igual a LIMIT_MARGIN em ui_map.cpp (MotoGPS)
    boolean speeding() { return limit > 0 && speedKmh > limit + LIMIT_MARGIN; }

    String label = "";
}
