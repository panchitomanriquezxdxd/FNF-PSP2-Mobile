package com.fnfmobile.game;

import android.content.ClipData;
import android.content.ContentResolver;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import android.util.Log;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * Actividad principal: SDLActivity carga libSDL2.so y libmain.so (el motor del juego).
 * Ademas ofrece un selector de archivos para importar mods (.zip) a la carpeta de mods.
 */
public class FNFActivity extends SDLActivity {
    private static final int REQ_IMPORT_MOD = 4242;

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL2", "main"};
    }

    /** Llamado por JNI desde el codigo nativo (mods.cpp -> modsOpenPicker). */
    public void openModPicker() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                try {
                    Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                    i.addCategory(Intent.CATEGORY_OPENABLE);
                    i.setType("*/*");
                    i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                    startActivityForResult(i, REQ_IMPORT_MOD);
                } catch (Exception e) {
                    Log.e("FNF", "No se pudo abrir el selector de archivos", e);
                }
            }
        });
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQ_IMPORT_MOD || resultCode != RESULT_OK || data == null) return;
        final java.util.ArrayList<Uri> uris = new java.util.ArrayList<Uri>();
        ClipData clip = data.getClipData();
        if (clip != null) {
            for (int k = 0; k < clip.getItemCount(); k++) uris.add(clip.getItemAt(k).getUri());
        } else if (data.getData() != null) {
            uris.add(data.getData());
        }
        new Thread(new Runnable() {
            @Override
            public void run() {
                for (Uri u : uris) copyToMods(u);
            }
        }).start();
    }

    private String displayName(Uri uri) {
        String name = null;
        Cursor c = null;
        try {
            c = getContentResolver().query(uri, null, null, null, null);
            if (c != null && c.moveToFirst()) {
                int idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0) name = c.getString(idx);
            }
        } catch (Exception e) {
            Log.e("FNF", "displayName", e);
        } finally {
            if (c != null) c.close();
        }
        if (name == null) name = "mod" + System.currentTimeMillis() + ".zip";
        return name;
    }

    private void copyToMods(Uri uri) {
        try {
            File base = getExternalFilesDir(null);
            if (base == null) base = getFilesDir();
            File dir = new File(base, "mods");
            dir.mkdirs();
            String name = displayName(uri).replaceAll("[^A-Za-z0-9._ -]", "_");
            if (!name.toLowerCase().endsWith(".zip")) name = name + ".zip";
            // se copia como .part y se renombra al terminar, para que el juego no lea un zip incompleto
            File part = new File(dir, name + ".part");
            File dest = new File(dir, name);
            ContentResolver cr = getContentResolver();
            InputStream in = cr.openInputStream(uri);
            if (in == null) return;
            OutputStream out = new FileOutputStream(part);
            byte[] buf = new byte[1 << 16];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            out.close();
            in.close();
            if (!part.renameTo(dest)) Log.e("FNF", "No se pudo renombrar " + part);
        } catch (final Exception e) {
            Log.e("FNF", "Error importando mod", e);
            runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    Toast.makeText(FNFActivity.this, "No se pudo importar el archivo", Toast.LENGTH_LONG).show();
                }
            });
        }
    }
}
