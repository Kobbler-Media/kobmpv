package dev.kobbler.mpv;

import android.content.Context;
import android.view.Surface;

/**
 * One libmpv player (mpv's client API, see mpv/client.h). Every call is thread-safe except
 * {@link #waitEvent}, which one thread at a time drains. Negative returns are mpv error codes.
 */
public final class Mpv implements AutoCloseable {
    static {
        System.loadLibrary("kobmpv");
    }

    /** mpv_format, for {@link #get} and {@link #observe}. */
    public static final int FORMAT_NONE = 0;
    public static final int FORMAT_STRING = 1;
    public static final int FORMAT_FLAG = 3;
    public static final int FORMAT_INT64 = 4;
    public static final int FORMAT_DOUBLE = 5;

    /**
     * Lets {@code bd://mpls/N/https://…} open a Blu-ray image over HTTP range requests. Once per
     * process, before such a load; {@code caFile} (PEM) verifies https, null for none.
     */
    public static native void installDiscIo(String caFile);

    private long handle;

    public Mpv(Context context) {
        handle = nativeCreate(context.getApplicationContext());
        if (handle == 0) throw new IllegalStateException("mpv_create failed");
    }

    public int setOption(String name, String value) { return nativeSetOption(live(), name, value); }

    public int initialize() { return nativeInitialize(live()); }

    public int command(String... args) { return nativeCommand(live(), args, 0); }

    /** Answered by an {@link MpvEvent#COMMAND_REPLY} carrying {@code replyId}, which must not be 0. */
    public int commandAsync(long replyId, String... args) { return nativeCommand(live(), args, replyId); }

    public String getString(String name) { return nativeGetString(live(), name); }

    public Long getLong(String name) { return (Long) nativeGet(live(), name, FORMAT_INT64); }

    public Double getDouble(String name) { return (Double) nativeGet(live(), name, FORMAT_DOUBLE); }

    public Boolean getFlag(String name) { return (Boolean) nativeGet(live(), name, FORMAT_FLAG); }

    public int setString(String name, String value) { return nativeSetString(live(), name, value); }

    public int setLong(String name, long value) { return nativeSetLong(live(), name, value); }

    public int setDouble(String name, double value) { return nativeSetDouble(live(), name, value); }

    public int setFlag(String name, boolean value) { return nativeSetFlag(live(), name, value); }

    public int observe(String name, int format, long id) { return nativeObserve(live(), name, format, id); }

    public int requestLog(String level) { return nativeRequestLog(live(), level); }

    /** The window mpv's Android video outputs draw into, or null for none. */
    public int setSurface(Surface surface) { return nativeSetSurface(live(), surface); }

    /**
     * A transparent window over the video's, {@code width} by {@code height}, for the subtitles
     * vo=mediacodec_embed cannot put in its pictures; or null for none, and the old one is let go
     * of by the time this returns.
     */
    public void setSubtitleSurface(Surface surface, int width, int height) {
        nativeSetSubtitleSurface(live(), surface, width, height);
    }

    /** The next event, or null once {@code timeoutSeconds} pass without one (or on {@link #wakeup}). */
    public MpvEvent waitEvent(double timeoutSeconds) { return nativeWaitEvent(live(), timeoutSeconds); }

    public void wakeup() { nativeWakeup(live()); }

    /** Stops playback and frees the player; the event thread must have stopped waiting first. */
    @Override
    public synchronized void close() {
        if (handle == 0) return;
        long h = handle;
        handle = 0;
        nativeDestroy(h);
    }

    private long live() {
        long h = handle;
        if (h == 0) throw new IllegalStateException("mpv player closed");
        return h;
    }

    private static native long nativeCreate(Context context);
    private static native int nativeInitialize(long handle);
    private static native void nativeDestroy(long handle);
    private static native void nativeWakeup(long handle);
    private static native int nativeSetOption(long handle, String name, String value);
    private static native int nativeCommand(long handle, String[] args, long replyId);
    private static native String nativeGetString(long handle, String name);
    private static native Object nativeGet(long handle, String name, int format);
    private static native int nativeSetString(long handle, String name, String value);
    private static native int nativeSetLong(long handle, String name, long value);
    private static native int nativeSetDouble(long handle, String name, double value);
    private static native int nativeSetFlag(long handle, String name, boolean value);
    private static native int nativeObserve(long handle, String name, int format, long id);
    private static native int nativeRequestLog(long handle, String level);
    private static native int nativeSetSurface(long handle, Surface surface);
    private static native void nativeSetSubtitleSurface(long handle, Surface surface, int width, int height);
    private static native MpvEvent nativeWaitEvent(long handle, double timeoutSeconds);
}
