package nl.prive.vrport;

// Startscherm van de deelbare variant ("port"). De app bevat geen spelbestanden: de gebruiker wijst zijn eigen
// Vakantie Racer-cd aan (een map met de inhoud van de cd, of een ISO-bestand) en de app kopieert daaruit wat de
// engine nodig heeft naar zijn eigen map (getExternalFilesDir()/data, dezelfde plek als bij deploy.sh --data):
//   - data/* behalve submappen en filmpjes (.avi/.mpg), maar wel intro1.mpg (introfilmpje)
//   - data/MenuData/* (menu, plaatjes, stemmen, personagefilmpjes)
//   - VRACER.HLP uit de hoofdmap van de cd (helpteksten) naar data/
// Daarna start "Spelen" de engine (SDLActivity). Geen extra rechten nodig: de keuze loopt via het
// Android-bestandskiezerscherm (Storage Access Framework).

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

import org.libsdl.app.SDLActivity;

public class LauncherActivity extends Activity {
    private static final int REQ_ISO = 1, REQ_DIR = 2;

    private TextView status;
    private Button play, pickIso, pickDir;
    private volatile boolean busy = false;

    // ---------------------------------------------------------------- scherm
    // In de stijl van de menuschermen van het spel, maar zelf getekend (geen plaatjes uit het origineel):
    // oranje/gele zonnestralen, donker roodbruin frame met zilveren rand, oranje panelen, gele titel met bruine
    // schaduw, roomkleurige knoppen met bruine tekst en een groene rand bij focus (gamepad).
    static final int YELLOW = Color.rgb(255, 222, 0), ORANGE = Color.rgb(255, 165, 0), ORANGE2 = Color.rgb(255, 140, 0),
            FRAME = Color.rgb(140, 57, 33), BROWN = Color.rgb(98, 40, 14), SILVER = Color.rgb(200, 200, 205),
            CREAM = Color.rgb(255, 255, 204), FOCUS = Color.rgb(90, 255, 90);

    // achtergrond: zonnestralen vanuit linksboven, zoals achter de menu's
    static final class Sunburst extends View {
        final android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        Sunburst(android.content.Context c) { super(c); }
        @Override protected void onDraw(android.graphics.Canvas cv) {
            int w = getWidth(), h = getHeight();
            cv.drawColor(YELLOW);
            float cx = w * 0.12f, cy = h * 0.1f, r = (float) Math.hypot(w, h) * 1.2f;
            p.setColor(ORANGE2);
            for (int k = 0; k < 24; k += 2) {
                double a0 = k * Math.PI / 12, a1 = (k + 1) * Math.PI / 12;
                android.graphics.Path path = new android.graphics.Path();
                path.moveTo(cx, cy);
                path.lineTo(cx + (float) Math.cos(a0) * r, cy + (float) Math.sin(a0) * r);
                path.lineTo(cx + (float) Math.cos(a1) * r, cy + (float) Math.sin(a1) * r);
                path.close();
                cv.drawPath(path, p);
            }
        }
    }

    private android.graphics.drawable.GradientDrawable box(int fill, int stroke, int strokeDp, int radiusDp) {
        android.graphics.drawable.GradientDrawable g = new android.graphics.drawable.GradientDrawable();
        g.setColor(fill);
        g.setStroke(dp(strokeDp), stroke);
        g.setCornerRadius(dp(radiusDp));
        return g;
    }

    // Schaal: het scherm is ontworpen voor ~680×480 dp (Retroid). Op een telefoon in liggende stand is er minder
    // hoogte; dan wordt alles (maten en tekst) evenredig kleiner zodat het geheel past.
    private float scale = 1f;

    private void ts(TextView v, float sp) { v.setTextSize(android.util.TypedValue.COMPLEX_UNIT_DIP, sp * scale); }

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
        float wDp = dm.widthPixels / dm.density, hDp = dm.heightPixels / dm.density;
        scale = Math.min(1f, Math.min(wDp / 700f, hDp / 500f));
        android.widget.FrameLayout root = new android.widget.FrameLayout(this);
        root.addView(new Sunburst(this));

        // groot frame (roodbruin met zilveren rand), daarbinnen een oranje paneel
        LinearLayout frame = new LinearLayout(this);
        frame.setOrientation(LinearLayout.VERTICAL);
        frame.setBackground(box(FRAME, SILVER, 3, 28));
        frame.setPadding(dp(18), dp(10), dp(18), dp(18));
        android.widget.ScrollView sv = new android.widget.ScrollView(this);
        sv.setFillViewport(true);
        android.widget.FrameLayout holder = new android.widget.FrameLayout(this);
        holder.addView(frame, new android.widget.FrameLayout.LayoutParams(dp(640), ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        sv.addView(holder, new android.widget.FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        root.addView(sv, new android.widget.FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        TextView title = new TextView(this);
        title.setText("Vakantieracer Android");
        title.setTextColor(YELLOW);
        ts(title, 32);
        title.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
        title.setShadowLayer(dp(2), dp(2), dp(2), BROWN);
        title.setPadding(dp(8), 0, 0, dp(6));
        frame.addView(title);

        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER_HORIZONTAL);
        panel.setBackground(box(ORANGE, SILVER, 2, 18));
        panel.setPadding(dp(20), dp(14), dp(20), dp(16));
        frame.addView(panel);

        TextView info = new TextView(this);
        info.setText("Deze app bevat geen spelbestanden. Je hebt je eigen cd van Vakantie Racer nodig: "
                + "kies het ISO-bestand van de cd, of een map met de inhoud van de cd. "
                + "De app kopieert daar eenmalig de spelbestanden uit (ongeveer 240 MB).");
        info.setTextColor(BROWN);
        ts(info, 15);
        info.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
        info.setGravity(Gravity.CENTER);
        info.setPadding(0, 0, 0, dp(10));
        panel.addView(info);

        play = button("Spelen", v -> startGame());
        pickIso = button("Kies ISO-bestand van de cd", v -> chooseIso());
        pickDir = button("Kies map met de inhoud van de cd", v -> chooseDir());
        panel.addView(play);
        panel.addView(pickIso);
        panel.addView(pickDir);

        // statusregel in een licht tekstvak, zoals de tekstvakken onder in de menu's
        status = new TextView(this);
        status.setTextColor(BROWN);
        ts(status, 15);
        status.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
        status.setGravity(Gravity.CENTER);
        status.setBackground(box(Color.rgb(255, 196, 60), SILVER, 2, 12));
        status.setPadding(dp(12), dp(8), dp(12), dp(8));
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        slp.topMargin = dp(12);
        frame.addView(status, slp);

        setContentView(root);
        refresh();
    }

    private Button button(String text, View.OnClickListener l) {
        Button bt = new Button(this);
        bt.setText(text);
        bt.setAllCaps(false);
        ts(bt, 18);
        bt.setTextColor(new android.content.res.ColorStateList(
                new int[][]{{-android.R.attr.state_enabled}, {}}, new int[]{Color.rgb(150, 120, 100), BROWN}));
        bt.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
        // roomkleurige knop met zilveren rand; focus (gamepad) = groene rand, ingedrukt = iets donkerder, uit = grijzig
        android.graphics.drawable.StateListDrawable sl = new android.graphics.drawable.StateListDrawable();
        sl.addState(new int[]{android.R.attr.state_pressed}, box(Color.rgb(240, 225, 150), SILVER, 2, 22));
        sl.addState(new int[]{android.R.attr.state_focused}, box(CREAM, FOCUS, 4, 22));
        sl.addState(new int[]{-android.R.attr.state_enabled}, box(Color.rgb(230, 215, 170), SILVER, 2, 22));
        sl.addState(new int[]{}, box(CREAM, SILVER, 2, 22));
        bt.setBackground(sl);
        bt.setStateListAnimator(null);
        bt.setOnClickListener(l);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(400), dp(52));
        lp.topMargin = dp(8);
        bt.setLayoutParams(lp);
        bt.setFocusable(true);  // gamepad/d-pad: knoppen zijn te kiezen met A
        return bt;
    }

    private int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density * scale); }

    private void refresh() {
        boolean ok = haveData();
        play.setEnabled(ok && !busy);
        pickIso.setEnabled(!busy);
        pickDir.setEnabled(!busy);
        if (!busy) {
            status.setText(ok ? "Spelbestanden gevonden. Veel plezier!"
                              : "Nog geen spelbestanden. Kies hierboven je cd (ISO of map).");
            (ok ? play : pickIso).requestFocus();
        }
    }

    private void say(String s) { runOnUiThread(() -> status.setText(s)); }

    private void startGame() {
        if (!haveData()) { refresh(); return; }
        startActivity(new Intent(this, SDLActivity.class));
    }

    // ---------------------------------------------------------------- controle

    private File dataDir() { return new File(getExternalFilesDir(null), "data"); }

    // hoofdletterongevoelig zoeken (de engine leest ook zo)
    private static boolean hasFile(File dir, String name) {
        String[] list = dir.list();
        if (list == null) return false;
        for (String n : list) if (n.equalsIgnoreCase(name)) return true;
        return false;
    }

    private static File child(File dir, String name) {
        String[] list = dir.list();
        if (list != null) for (String n : list) if (n.equalsIgnoreCase(name)) return new File(dir, n);
        return new File(dir, name);
    }

    private boolean haveData() {
        File d = dataDir();
        return hasFile(d, "rcs.IMG") && hasFile(d, "rcs.ind") && hasFile(d, "game.ini") && hasFile(d, "spel.dat")
                && hasFile(child(d, "MenuData"), "Menu.exe");
    }

    // ---------------------------------------------------------------- kiezen

    private void chooseIso() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        startActivityForResult(i, REQ_ISO);
    }

    private void chooseDir() {
        startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), REQ_DIR);
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (res != RESULT_OK || data == null || data.getData() == null) return;
        final Uri uri = data.getData();
        busy = true;
        refresh();
        status.setText("Bezig met lezen…");
        new Thread(() -> {
            String err = null;
            try {
                if (req == REQ_ISO) importIso(uri);
                else importTree(uri);
            } catch (Throwable e) {
                err = e.getMessage() != null ? e.getMessage() : e.toString();
                android.util.Log.e("VRPort", "importeren mislukt", e);
            }
            final String fe = err;
            runOnUiThread(() -> {
                busy = false;
                refresh();
                if (fe != null) {
                    status.setText("Mislukt: " + fe);
                    new android.app.AlertDialog.Builder(this).setTitle("Spelbestanden kopiëren mislukt")
                            .setMessage(fe + "\n\nTip: zet het ISO-bestand in de map Downloads op je toestel en kies het daar, "
                                    + "of kies een map met de inhoud van de cd.")
                            .setPositiveButton("OK", null).show();
                }
                else if (!haveData()) status.setText("Niet alle spelbestanden gevonden. Is dit de cd van Vakantie Racer?");
                else status.setText("Klaar! De spelbestanden staan erin. Kies Spelen.");
            });
        }).start();
    }

    // Welke bestanden uit data/ nodig zijn (zelfde regels als deploy.sh --data)
    private static boolean wantDataFile(String name) {
        String n = name.toLowerCase(Locale.ROOT);
        if (n.endsWith(".avi")) return false;
        if (n.endsWith(".mpg")) return n.equals("intro1.mpg");
        return true;
    }

    // ---------------------------------------------------------------- ISO (ISO 9660, met Joliet-namen als die er zijn)

    private static final class Entry {
        String name; long lba, size; boolean dir;
    }

    // Bron van het ISO: liefst met willekeurige toegang (FileChannel); sommige bestandskiezers (cloud, sommige
    // "Bestanden"-apps) geven alleen een stroom die je van voor naar achter leest. Dan lezen we alles op volgorde
    // (mappen en bestanden op oplopende sector), wat bij gewone cd-images ook kan.
    private interface Src extends java.io.Closeable {
        byte[] read(long pos, int n) throws IOException;
        void copy(long pos, long size, OutputStream out, long[] done) throws IOException;
    }

    private static final class ChanSrc implements Src {
        final ParcelFileDescriptor pfd; final FileInputStream fis; final FileChannel ch;
        ChanSrc(ParcelFileDescriptor p) { pfd = p; fis = new FileInputStream(p.getFileDescriptor()); ch = fis.getChannel(); }
        public byte[] read(long pos, int n) throws IOException {
            ByteBuffer bb = ByteBuffer.allocate(n);
            while (bb.hasRemaining()) if (ch.read(bb, pos + bb.position()) < 0) throw new IOException("ISO-bestand is te kort");
            return bb.array();
        }
        public void copy(long pos, long size, OutputStream out, long[] done) throws IOException {
            byte[] buf = new byte[1 << 20];
            while (size > 0) {
                int n = (int) Math.min(buf.length, size);
                ByteBuffer bb = ByteBuffer.wrap(buf, 0, n);
                while (bb.hasRemaining()) if (ch.read(bb, pos + bb.position()) < 0) throw new IOException("ISO-bestand is te kort");
                out.write(buf, 0, n);
                pos += n; size -= n; done[0] += n;
            }
        }
        public void close() throws IOException { fis.close(); pfd.close(); }
    }

    private static final class StreamSrc implements Src {
        final InputStream in; long cur = 0; final byte[] skipBuf = new byte[1 << 16];
        StreamSrc(InputStream i) { in = i; }
        private void seek(long pos) throws IOException {
            if (pos < cur) throw new IOException("dit ISO-bestand kan alleen op volgorde gelezen worden en de mappen staan in een "
                    + "onverwachte volgorde. Kopieer het ISO-bestand eerst naar de map Downloads op je toestel.");
            while (cur < pos) {
                int r = in.read(skipBuf, 0, (int) Math.min(skipBuf.length, pos - cur));
                if (r < 0) throw new IOException("ISO-bestand is te kort");
                cur += r;
            }
        }
        private void readFully(byte[] b, int off, int n) throws IOException {
            while (n > 0) { int r = in.read(b, off, n); if (r < 0) throw new IOException("ISO-bestand is te kort"); off += r; n -= r; cur += r; }
        }
        public byte[] read(long pos, int n) throws IOException { seek(pos); byte[] b = new byte[n]; readFully(b, 0, n); return b; }
        public void copy(long pos, long size, OutputStream out, long[] done) throws IOException {
            seek(pos);
            byte[] buf = new byte[1 << 20];
            while (size > 0) {
                int n = (int) Math.min(buf.length, size);
                readFully(buf, 0, n);
                out.write(buf, 0, n);
                size -= n; done[0] += n;
            }
        }
        public void close() throws IOException { in.close(); }
    }

    private Src openIso(Uri uri) throws IOException {
        try {
            ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(uri, "r");
            if (pfd != null) {
                ChanSrc c = new ChanSrc(pfd);
                try {
                    c.read(16 * 2048L, 2048);  // kan er gesprongen worden?
                    return c;
                } catch (IOException e) {
                    c.close();
                }
            }
        } catch (IOException | RuntimeException e) {
            android.util.Log.w("VRPort", "ISO niet doorzoekbaar, lees op volgorde", e);
        }
        InputStream in = getContentResolver().openInputStream(uri);
        if (in == null) throw new IOException("kan het bestand niet openen");
        return new StreamSrc(in);
    }

    private void importIso(Uri uri) throws IOException {
        try (Src src = openIso(uri)) {
            // volumebeschrijvingen vanaf sector 16: 1 = primair, 2 = aanvullend (Joliet: escape %/@, %/C of %/E)
            Entry root = null;
            boolean joliet = false;
            for (int sct = 16; sct < 64; sct++) {
                byte[] v = src.read(sct * 2048L, 2048);
                if (v[1] != 'C' || v[2] != 'D' || v[3] != '0' || v[4] != '0' || v[5] != '1')
                    throw new IOException("dit is geen ISO-bestand van een cd");
                int type = v[0] & 0xff;
                if (type == 255) break;
                boolean isJoliet = type == 2 && v[88] == '%' && v[89] == '/' && (v[90] == '@' || v[90] == 'C' || v[90] == 'E');
                if (type == 1 && root == null || isJoliet) {
                    Entry e = new Entry();
                    e.lba = u32(v, 156 + 2); e.size = u32(v, 156 + 10); e.dir = true; e.name = "";
                    root = e; joliet = isJoliet;
                }
            }
            if (root == null) throw new IOException("dit is geen ISO-bestand van een cd");
            say("ISO gevonden, mappen lezen…");
            List<Entry> top = listIso(src, root, joliet);
            Entry dataE = find(top, "data", true);
            if (dataE == null) throw new IOException("map 'data' niet gevonden: is dit de cd van Vakantie Racer?");
            List<Entry> data = listIso(src, dataE, joliet);
            Entry menuE = find(data, "MenuData", true);
            if (menuE == null) throw new IOException("map 'data/MenuData' niet gevonden");
            List<Entry> menu = listIso(src, menuE, joliet);

            List<Entry> todo = new ArrayList<>();
            File d = dataDir(), md = new File(d, "MenuData");
            md.mkdirs();
            java.util.Map<Entry, File> dest = new java.util.HashMap<>();
            for (Entry e : data) if (!e.dir && wantDataFile(e.name)) { todo.add(e); dest.put(e, new File(d, e.name)); }
            for (Entry e : menu) if (!e.dir) { todo.add(e); dest.put(e, new File(md, e.name)); }
            Entry hlp = find(top, "VRACER.HLP", false);
            if (hlp != null) { todo.add(hlp); dest.put(hlp, new File(d, hlp.name)); }
            // op volgorde van de schijf (nodig voor een stroom, en sneller)
            java.util.Collections.sort(todo, (a, b2) -> Long.compare(a.lba, b2.lba));

            long total = 0;
            for (Entry e : todo) total += e.size;
            long[] done = {0};
            for (int i = 0; i < todo.size(); i++) {
                Entry e = todo.get(i);
                try (OutputStream out = new FileOutputStream(dest.get(e))) {
                    src.copy(e.lba * 2048L, e.size, out, done);
                }
                say(progress(i + 1, todo.size(), done[0], total));
            }
        }
    }

    private static long u32(byte[] b, int o) {
        return (b[o] & 0xffL) | (b[o + 1] & 0xffL) << 8 | (b[o + 2] & 0xffL) << 16 | (b[o + 3] & 0xffL) << 24;
    }

    // mapinhoud: records lopen niet over een sectorgrens (lengte 0 = rest van de sector overslaan)
    private static List<Entry> listIso(Src src, Entry dir, boolean joliet) throws IOException {
        List<Entry> out = new ArrayList<>();
        byte[] d = src.read(dir.lba * 2048L, (int) dir.size);
        int p = 0;
        while (p < d.length) {
            int len = d[p] & 0xff;
            if (len == 0) { p = (p / 2048 + 1) * 2048; continue; }
            int nl = d[p + 32] & 0xff;
            boolean special = nl == 1 && (d[p + 33] == 0 || d[p + 33] == 1);  // "." en ".."
            if (!special) {
                Entry e = new Entry();
                e.lba = u32(d, p + 2); e.size = u32(d, p + 10); e.dir = (d[p + 25] & 2) != 0;
                String n = joliet ? new String(d, p + 33, nl, StandardCharsets.UTF_16BE)
                                  : new String(d, p + 33, nl, StandardCharsets.ISO_8859_1);
                int semi = n.indexOf(';');
                if (semi >= 0) n = n.substring(0, semi);
                if (n.endsWith(".")) n = n.substring(0, n.length() - 1);
                e.name = n;
                out.add(e);
            }
            p += len;
        }
        return out;
    }

    private static Entry find(List<Entry> list, String name, boolean dir) {
        for (Entry e : list) if (e.dir == dir && e.name.equalsIgnoreCase(name)) return e;
        return null;
    }

    // ---------------------------------------------------------------- map (Storage Access Framework)

    private static final class Doc {
        String id, name; boolean dir; long size;
    }

    private List<Doc> listTree(Uri tree, String docId) {
        List<Doc> out = new ArrayList<>();
        Uri kids = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId);
        String[] cols = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                         DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE};
        try (Cursor c = getContentResolver().query(kids, cols, null, null, null)) {
            while (c != null && c.moveToNext()) {
                Doc d = new Doc();
                d.id = c.getString(0); d.name = c.getString(1);
                d.dir = DocumentsContract.Document.MIME_TYPE_DIR.equals(c.getString(2));
                d.size = c.isNull(3) ? 0 : c.getLong(3);
                out.add(d);
            }
        }
        return out;
    }

    private static Doc findDoc(List<Doc> list, String name, boolean dir) {
        for (Doc d : list) if (d.dir == dir && d.name != null && d.name.equalsIgnoreCase(name)) return d;
        return null;
    }

    private void importTree(Uri tree) throws IOException {
        String rootId = DocumentsContract.getTreeDocumentId(tree);
        List<Doc> top = listTree(tree, rootId);
        // gekozen: de hoofdmap van de cd (met data/), of de map data zelf
        List<Doc> data;
        Doc hlp = findDoc(top, "VRACER.HLP", false);
        Doc dataD = findDoc(top, "data", true);
        if (dataD != null) data = listTree(tree, dataD.id);
        else if (findDoc(top, "rcs.IMG", false) != null) data = top;
        else throw new IOException("in deze map staat geen 'data'-map van Vakantie Racer");
        Doc menuD = findDoc(data, "MenuData", true);
        if (menuD == null) throw new IOException("map 'data/MenuData' niet gevonden");
        List<Doc> menu = listTree(tree, menuD.id);

        List<Doc> todo = new ArrayList<>();
        List<File> dest = new ArrayList<>();
        File d = dataDir(), md = new File(d, "MenuData");
        md.mkdirs();
        for (Doc x : data) if (!x.dir && wantDataFile(x.name)) { todo.add(x); dest.add(new File(d, x.name)); }
        for (Doc x : menu) if (!x.dir) { todo.add(x); dest.add(new File(md, x.name)); }
        if (hlp != null) { todo.add(hlp); dest.add(new File(d, hlp.name)); }

        long total = 0, done = 0;
        for (Doc x : todo) total += x.size;
        byte[] buf = new byte[1 << 20];
        for (int i = 0; i < todo.size(); i++) {
            Uri u = DocumentsContract.buildDocumentUriUsingTree(tree, todo.get(i).id);
            try (InputStream in = getContentResolver().openInputStream(u); OutputStream out = new FileOutputStream(dest.get(i))) {
                if (in == null) throw new IOException("kan " + todo.get(i).name + " niet lezen");
                for (int n; (n = in.read(buf)) > 0; ) { out.write(buf, 0, n); done += n; }
            }
            say(progress(i + 1, todo.size(), done, total));
        }
    }

    private static String progress(int i, int n, long done, long total) {
        return String.format(Locale.ROOT, "Kopiëren… %d van %d bestanden (%d van %d MB)", i, n,
                done >> 20, Math.max(1, total >> 20));
    }
}
