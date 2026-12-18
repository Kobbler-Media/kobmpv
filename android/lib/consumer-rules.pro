# Built and called by name from libkobmpv.so.
-keep class dev.kobbler.mpv.MpvEvent { <init>(...); }
-keepclasseswithmembernames class dev.kobbler.mpv.Mpv { native <methods>; }
