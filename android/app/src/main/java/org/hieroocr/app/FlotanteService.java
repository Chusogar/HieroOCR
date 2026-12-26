package org.hieroocr.app;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.RectF;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.Image;
import android.media.ImageReader;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Looper;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.ByteBuffer;

/**
 * Botón flotante de HieroOCR: un círculo siempre encima de las demás aplicaciones
 * (permiso «Mostrar sobre otras aplicaciones»). Al tocarlo se fotografía la pantalla
 * con MediaProjection y la foto se abre en HieroOCR para rodear los jeroglíficos y
 * buscarlos en el diccionario (src/gui.c, REQ_CAPTURE). Al terminar, HieroOCR vuelve
 * al fondo y el botón aparece otra vez.
 *
 * Arrastrar mueve el botón; una pulsación larga, o «Cerrar» en la notificación, lo
 * quita y deja de fotografiar la pantalla.
 */
public class FlotanteService extends Service {
    private static final String TAG = "hieroocr";
    private static final String CANAL = "flotante";
    static final String EXTRA_CODE = "codigo", EXTRA_DATA = "datos", ACTION_STOP = "org.hieroocr.app.PARAR";

    private static FlotanteService self;

    private WindowManager wm;
    private View bubble;
    private WindowManager.LayoutParams lp;
    private MediaProjection projection;
    private VirtualDisplay display;
    private ImageReader reader;
    private HandlerThread thread;
    private Handler bg;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private Image last;                 /* la última imagen de la pantalla */
    private final Object lock = new Object();
    private int sw, sh;
    private boolean busy;

    private static String t(String es) {
        return HieroActivity.t(es);
    }

    static boolean running() {
        return self != null;
    }

    /** HieroOCR ha terminado con la foto: vuelve el botón. */
    static void showBubble() {
        FlotanteService s = self;
        if (s != null)
            s.ui.post(() -> {
                s.busy = false;
                if (s.bubble != null)
                    s.bubble.setVisibility(View.VISIBLE);
            });
    }

    @Override
    public IBinder onBind(Intent i) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_STOP.equals(intent.getAction())) {
            stopSelf();
            return START_NOT_STICKY;
        }
        startAsForeground();
        if (projection == null && intent != null) {
            int code = intent.getIntExtra(EXTRA_CODE, 0);
            Intent data = intent.getParcelableExtra(EXTRA_DATA);
            MediaProjectionManager mpm = (MediaProjectionManager) getSystemService(MEDIA_PROJECTION_SERVICE);
            try {
                projection = data != null ? mpm.getMediaProjection(code, data) : null;
            } catch (Exception e) {
                Log.e(TAG, "MediaProjection", e);
            }
            if (projection == null) {
                stopSelf();
                return START_NOT_STICKY;
            }
            startCapture();
        }
        self = this;
        if (bubble == null)
            addBubble();
        return START_NOT_STICKY;
    }

    private void startAsForeground() {
        NotificationManager nm = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        Notification.Builder b;
        if (Build.VERSION.SDK_INT >= 26) {
            nm.createNotificationChannel(new NotificationChannel(CANAL, t("Botón flotante"),
                                                                 NotificationManager.IMPORTANCE_LOW));
            b = new Notification.Builder(this, CANAL);
        } else {
            b = new Notification.Builder(this);
        }
        int pf = Build.VERSION.SDK_INT >= 23 ? PendingIntent.FLAG_IMMUTABLE : 0;
        PendingIntent stop = PendingIntent.getService(this, 1,
            new Intent(this, FlotanteService.class).setAction(ACTION_STOP), pf);
        PendingIntent open = PendingIntent.getActivity(this, 2, new Intent(this, HieroActivity.class), pf);
        b.setSmallIcon(R.mipmap.ic_launcher)
         .setContentTitle("HieroOCR")
         .setContentText(t("Toca el botón flotante para buscar jeroglíficos de la pantalla."))
         .setContentIntent(open)
         .setOngoing(true)
         .addAction(new Notification.Action.Builder(null, t("Cerrar"), stop).build());
        Notification n = b.build();
        if (Build.VERSION.SDK_INT >= 29)
            startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
        else
            startForeground(1, n);
    }

    /* Una sola pantalla virtual para todo el rato (en Android 14 no se puede crear otra
     * con el mismo permiso): se guarda siempre la última imagen. */
    private void startCapture() {
        DisplayMetrics dm = new DisplayMetrics();
        wm = (WindowManager) getSystemService(WINDOW_SERVICE);
        wm.getDefaultDisplay().getRealMetrics(dm);
        sw = dm.widthPixels;
        sh = dm.heightPixels;
        thread = new HandlerThread("captura");
        thread.start();
        bg = new Handler(thread.getLooper());
        projection.registerCallback(new MediaProjection.Callback() {
            @Override
            public void onStop() {
                ui.post(FlotanteService.this::stopSelf);
            }
        }, ui);
        reader = ImageReader.newInstance(sw, sh, PixelFormat.RGBA_8888, 3);
        reader.setOnImageAvailableListener(r -> {
            Image im = null;
            try {
                im = r.acquireLatestImage();
            } catch (IllegalStateException e) {
                return;
            }
            if (im == null)
                return;
            synchronized (lock) {
                if (last != null)
                    last.close();
                last = im;
            }
        }, bg);
        display = projection.createVirtualDisplay("hieroocr", sw, sh, dm.densityDpi,
            DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, reader.getSurface(), null, bg);
    }

    private static Bitmap bubbleBitmap(Context c, int d) {
        Bitmap bm = Bitmap.createBitmap(d, d, Bitmap.Config.ARGB_8888);
        Canvas cv = new Canvas(bm);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(0xFFD6A840);   /* aro dorado */
        cv.drawCircle(d / 2f, d / 2f, d / 2f - 1, p);
        p.setColor(0xFF1C3460);   /* azul lapislázuli */
        cv.drawCircle(d / 2f, d / 2f, d / 2f - d / 12f, p);
        Bitmap icon = BitmapFactory.decodeResource(c.getResources(), R.mipmap.ic_launcher);
        if (icon != null) {
            Paint ip = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
            float r = d * 0.34f;
            android.graphics.Path clip = new android.graphics.Path();
            clip.addCircle(d / 2f, d / 2f, r, android.graphics.Path.Direction.CW);
            cv.save();
            cv.clipPath(clip);
            cv.drawBitmap(icon, new Rect(0, 0, icon.getWidth(), icon.getHeight()),
                          new RectF(d / 2f - r, d / 2f - r, d / 2f + r, d / 2f + r), ip);
            cv.restore();
        }
        return bm;
    }

    private void addBubble() {
        if (wm == null)
            wm = (WindowManager) getSystemService(WINDOW_SERVICE);
        final int d = (int) (60 * getResources().getDisplayMetrics().density);
        final Bitmap bm = bubbleBitmap(this, d);
        bubble = new View(this) {
            @Override
            protected void onDraw(Canvas c) {
                c.drawBitmap(bm, 0, 0, null);
            }
        };
        bubble.setContentDescription(t("Buscar jeroglíficos de la pantalla"));
        int type = Build.VERSION.SDK_INT >= 26 ? WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
                                               : WindowManager.LayoutParams.TYPE_PHONE;
        lp = new WindowManager.LayoutParams(d, d, type,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
            PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.TOP | Gravity.START;
        android.content.SharedPreferences sp = getSharedPreferences("flotante", MODE_PRIVATE);
        DisplayMetrics dm = getResources().getDisplayMetrics();
        lp.x = sp.getInt("x", dm.widthPixels - d - d / 4);
        lp.y = sp.getInt("y", dm.heightPixels * 2 / 3);
        bubble.setOnTouchListener(new View.OnTouchListener() {
            float x0, y0;
            int px0, py0;
            boolean moved;
            final Runnable longPress = () -> {
                Toast.makeText(FlotanteService.this, t("Botón flotante cerrado."), Toast.LENGTH_SHORT).show();
                stopSelf();
            };

            @Override
            public boolean onTouch(View v, MotionEvent e) {
                switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    x0 = e.getRawX();
                    y0 = e.getRawY();
                    px0 = lp.x;
                    py0 = lp.y;
                    moved = false;
                    ui.postDelayed(longPress, 900);
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(e.getRawX() - x0) + Math.abs(e.getRawY() - y0) > d / 6f) {
                        moved = true;
                        ui.removeCallbacks(longPress);
                    }
                    if (moved && bubble != null) {
                        lp.x = px0 + (int) (e.getRawX() - x0);
                        lp.y = py0 + (int) (e.getRawY() - y0);
                        wm.updateViewLayout(bubble, lp);
                    }
                    return true;
                case MotionEvent.ACTION_UP:
                    ui.removeCallbacks(longPress);
                    if (moved)
                        sp.edit().putInt("x", lp.x).putInt("y", lp.y).apply();
                    else if (self != null)
                        capture();
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    ui.removeCallbacks(longPress);
                    return true;
                }
                return false;
            }
        });
        try {
            wm.addView(bubble, lp);
        } catch (Exception e) {
            Log.e(TAG, "no se puede poner el botón flotante", e);
            bubble = null;
            stopSelf();
        }
    }

    /* Se esconde el botón, se espera una imagen sin él y se guarda en un PNG. */
    private void capture() {
        if (busy || reader == null)
            return;
        busy = true;
        bubble.setVisibility(View.INVISIBLE);
        ui.postDelayed(() -> bg.post(this::saveAndOpen), 300);
    }

    private void saveAndOpen() {
        Bitmap bm = null;
        synchronized (lock) {
            if (last != null) {
                Image.Plane pl = last.getPlanes()[0];
                ByteBuffer buf = pl.getBuffer();
                int ps = pl.getPixelStride(), rs = pl.getRowStride();
                int w = last.getWidth(), h = last.getHeight();
                Bitmap full = Bitmap.createBitmap(rs / ps, h, Bitmap.Config.ARGB_8888);
                buf.rewind();
                full.copyPixelsFromBuffer(buf);
                bm = rs / ps == w ? full : Bitmap.createBitmap(full, 0, 0, w, h);
            }
        }
        File f = new File(getCacheDir(), "captura-pantalla.png");
        boolean ok = false;
        if (bm != null) {
            try (FileOutputStream out = new FileOutputStream(f)) {
                ok = bm.compress(Bitmap.CompressFormat.PNG, 100, out);
            } catch (Exception e) {
                Log.e(TAG, "no se puede guardar la captura", e);
            }
        }
        if (!ok) {
            ui.post(() -> {
                Toast.makeText(this, t("No se ha podido fotografiar la pantalla."), Toast.LENGTH_SHORT).show();
                busy = false;
                if (bubble != null)
                    bubble.setVisibility(View.VISIBLE);
            });
            return;
        }
        Intent i = new Intent(this, HieroActivity.class);
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        i.putExtra("captura", f.getAbsolutePath());
        ui.post(() -> startActivity(i));
    }

    @Override
    public void onDestroy() {
        self = null;
        if (bubble != null) {
            try {
                wm.removeView(bubble);
            } catch (Exception ignored) {
            }
            bubble = null;
        }
        synchronized (lock) {
            if (last != null)
                last.close();
            last = null;
        }
        if (display != null)
            display.release();
        if (reader != null)
            reader.close();
        if (projection != null)
            projection.stop();
        if (thread != null)
            thread.quitSafely();
        display = null;
        reader = null;
        projection = null;
        super.onDestroy();
    }
}
