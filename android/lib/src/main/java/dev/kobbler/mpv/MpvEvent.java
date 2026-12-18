package dev.kobbler.mpv;

/**
 * An mpv_event. {@link #name} and {@link #value} are a property change's name and value
 * (Long, Double, Boolean or String by the observed format), an ended file's error text, or a
 * log line's prefix and text; {@link #reason} is an ended file's mpv_end_file_reason or a log
 * line's level.
 */
public final class MpvEvent {
    public static final int SHUTDOWN = 1;
    public static final int LOG_MESSAGE = 2;
    public static final int COMMAND_REPLY = 5;
    public static final int START_FILE = 6;
    public static final int END_FILE = 7;
    public static final int FILE_LOADED = 8;
    public static final int VIDEO_RECONFIG = 17;
    public static final int AUDIO_RECONFIG = 18;
    public static final int SEEK = 20;
    public static final int PLAYBACK_RESTART = 21;
    public static final int PROPERTY_CHANGE = 22;

    public static final int END_EOF = 0;
    public static final int END_STOP = 2;
    public static final int END_QUIT = 3;
    public static final int END_ERROR = 4;
    public static final int END_REDIRECT = 5;

    public final int id;
    public final int error;
    public final long replyId;
    public final String name;
    public final Object value;
    public final int reason;

    MpvEvent(int id, int error, long replyId, String name, Object value, int reason) {
        this.id = id;
        this.error = error;
        this.replyId = replyId;
        this.name = name;
        this.value = value;
        this.reason = reason;
    }

    @Override
    public String toString() {
        return "MpvEvent(" + id + ", " + name + "=" + value + ", reason " + reason + ", error " + error + ")";
    }
}
