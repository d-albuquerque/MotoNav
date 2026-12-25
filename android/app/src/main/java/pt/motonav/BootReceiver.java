package pt.motonav;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Com o controlo pelo iPhone ativo, a app volta sozinha quando o telemovel reinicia ou ela e atualizada. */
public final class BootReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context c, Intent i) {
        String a = i.getAction();
        if (!Intent.ACTION_BOOT_COMPLETED.equals(a) && !Intent.ACTION_MY_PACKAGE_REPLACED.equals(a)) return;
        Hub h = Hub.get(c);
        if (h.remote.on()) h.keepAlive(false);
    }
}
