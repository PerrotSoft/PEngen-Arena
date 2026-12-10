package org.pengine.game;

import android.app.NativeActivity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;
import java.io.*;
import java.util.zip.*;
import android.graphics.Rect;
import android.os.Bundle;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.TextView;

/**
 * NativeActivity + невидимое поле ввода: обычная системная клавиатура Android для консоли движка.
 * Текст и Backspace/Enter уходят в C++ (nativeText / nativeKey), высота клавиатуры — в nativeKeyboardHeight.
 * Поле всегда содержит один «маркер» (пробел): так Backspace заметен на любой клавиатуре, даже когда пользователь ничего не вводил.
 */
public class PengineActivity extends NativeActivity {
    static boolean nativeOk = false;
    static {
        // Явно загружаем libpengine.so в загрузчик классов этой Activity: без этого JNI-функции ниже могут «не находиться» (UnsatisfiedLinkError)
        try { System.loadLibrary("pengine"); nativeOk = true; } catch (Throwable t) { android.util.Log.e("Pengine", "loadLibrary(pengine): " + t); }
    }
    static native void nativeText(String s);
    static native void nativeKey(int code);            // 1 — Backspace, 2 — Enter
    static native void nativeKeyboardHeight(int px);
    // Обёртки: если нативная функция недоступна, приложение не падает (клавиатура консоли просто не работает)
    static void sText(String s) { if (!nativeOk) return; try { nativeText(s); } catch (Throwable t) { nativeOk = false; android.util.Log.e("Pengine", "nativeText: " + t); } }
    static void sKey(int c) { if (!nativeOk) return; try { nativeKey(c); } catch (Throwable t) { nativeOk = false; android.util.Log.e("Pengine", "nativeKey: " + t); } }
    static void sKbHeight(int px) { if (!nativeOk) return; try { nativeKeyboardHeight(px); } catch (Throwable t) { nativeOk = false; android.util.Log.e("Pengine", "nativeKeyboardHeight: " + t); } }

    private EditText edit;
    private boolean busy = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        runOnUiThread(new Runnable() { public void run() { setupInput(); } });
    }

    private void setupInput() {
        edit = new EditText(this);
        edit.setText(" ");
        edit.setSelection(1);
        edit.setAlpha(0f);
        edit.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD);
        edit.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_ACTION_DONE);
        edit.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
            public void onTextChanged(CharSequence s, int a, int b, int c) {}
            public void afterTextChanged(Editable s) {
                if (busy) return;
                String t = s.toString();
                if (t.equals(" ")) return;
                busy = true;
                if (t.length() == 0) sKey(1);                 // маркер стёрт — это Backspace
                else if (t.charAt(0) == ' ') sText(t.substring(1));
                else sText(t);
                s.replace(0, s.length(), " ");
                edit.setSelection(1);
                busy = false;
            }
        });
        edit.setOnKeyListener(new View.OnKeyListener() {
            public boolean onKey(View v, int code, KeyEvent ev) {
                if (ev.getAction() != KeyEvent.ACTION_DOWN) return false;
                if (code == KeyEvent.KEYCODE_ENTER) { sKey(2); return true; }
                if (code == KeyEvent.KEYCODE_DEL) { sKey(1); return true; }
                return false;
            }
        });
        edit.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int action, KeyEvent ev) { sKey(2); return true; }
        });
        addContentView(edit, new ViewGroup.LayoutParams(2, 2));

        final View root = getWindow().getDecorView();
        root.getViewTreeObserver().addOnGlobalLayoutListener(new ViewTreeObserver.OnGlobalLayoutListener() {
            int last = -1;
            public void onGlobalLayout() {
                Rect r = new Rect();
                root.getWindowVisibleDisplayFrame(r);
                int full = root.getRootView().getHeight();
                int kb = full - r.bottom;
                if (kb < full / 6) kb = 0;                             // меньше шестой части экрана — это не клавиатура
                if (kb != last) { last = kb; sKbHeight(kb); }
            }
        });
    }

    /** Вызывается из C++ (Window::ShowKeyboard). */
    public void showKeyboard(final boolean show) {
        runOnUiThread(new Runnable() {
            public void run() {
                if (edit == null) return;
                InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
                if (imm == null) return;
                if (show) {
                    edit.requestFocus();
                    imm.showSoftInput(edit, InputMethodManager.SHOW_FORCED);
                } else {
                    imm.hideSoftInputFromWindow(edit.getWindowToken(), 0);
                }
            }
        });
    }

    // ---- Экспорт / импорт файлов игры (кнопки админ-панели; включаются настройкой admin.file_transfer=true) ----
    private static final int REQ_EXPORT = 7001, REQ_IMPORT = 7002;
    private String transferDir;

    private void toast(final String t) { runOnUiThread(new Runnable() { public void run() { Toast.makeText(PengineActivity.this, t, Toast.LENGTH_LONG).show(); } }); }

    /** Вызывается из C++: сохранить содержимое папки игры одним zip-архивом (выбор места — системный диалог). */
    public void exportFiles(final String dir) {
        transferDir = dir;
        runOnUiThread(new Runnable() { public void run() {
            Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType("application/zip"); i.putExtra(Intent.EXTRA_TITLE, "pengine_game_files.zip");
            startActivityForResult(i, REQ_EXPORT);
        } });
    }

    /** Вызывается из C++: выбрать zip-архив и распаковать в папку игры (существующие файлы заменяются). */
    public void importFiles(final String dir) {
        transferDir = dir;
        runOnUiThread(new Runnable() { public void run() {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("*/*");
            startActivityForResult(i, REQ_IMPORT);
        } });
    }

    @Override
    protected void onActivityResult(int req, int res, final Intent data) {
        super.onActivityResult(req, res, data);
        if ((req != REQ_EXPORT && req != REQ_IMPORT) || res != RESULT_OK || data == null || data.getData() == null || transferDir == null) return;
        final Uri uri = data.getData(); final File dir = new File(transferDir); final boolean exp = req == REQ_EXPORT;
        new Thread(new Runnable() { public void run() {
            try {
                if (exp) { OutputStream os = getContentResolver().openOutputStream(uri); int n = zipDir(dir, os); toast("Экспортировано файлов: " + n); }
                else { InputStream is = getContentResolver().openInputStream(uri); int n = unzipTo(is, dir); toast("Импортировано файлов: " + n + ". Перезапустите игру."); }
            } catch (Exception e) { toast("Ошибка: " + e); }
        } }).start();
    }

    private static int zipDir(File root, OutputStream os) throws IOException {
        int n = 0; ZipOutputStream z = new ZipOutputStream(new BufferedOutputStream(os));
        n = zipRec(root, root, z); z.close(); return n;
    }
    private static int zipRec(File root, File f, ZipOutputStream z) throws IOException {
        int n = 0; File[] list = f.listFiles(); if (list == null) return 0;
        byte[] buf = new byte[1 << 15];
        for (File c : list) {
            if (c.isDirectory()) { n += zipRec(root, c, z); continue; }
            if (c.getName().equals(".stamp")) continue;
            z.putNextEntry(new ZipEntry(root.toURI().relativize(c.toURI()).getPath()));
            FileInputStream in = new FileInputStream(c); int r; while ((r = in.read(buf)) > 0) z.write(buf, 0, r); in.close();
            z.closeEntry(); ++n;
        }
        return n;
    }
    private static int unzipTo(InputStream is, File dir) throws IOException {
        int n = 0; ZipInputStream z = new ZipInputStream(new BufferedInputStream(is)); ZipEntry e; byte[] buf = new byte[1 << 15];
        String base = dir.getCanonicalPath() + File.separator;
        while ((e = z.getNextEntry()) != null) {
            if (e.isDirectory()) continue;
            String name = e.getName(); String pre = dir.getName() + "/";
            if (name.startsWith(pre)) name = name.substring(pre.length());      // архив мог быть собран вместе с корневой папкой
            File out = new File(dir, name);
            if (!out.getCanonicalPath().startsWith(base)) continue;              // защита от путей вида ../
            File par = out.getParentFile(); if (par != null) par.mkdirs();
            FileOutputStream o = new FileOutputStream(out); int r; while ((r = z.read(buf)) > 0) o.write(buf, 0, r); o.close(); ++n;
        }
        z.close(); return n;
    }
}
