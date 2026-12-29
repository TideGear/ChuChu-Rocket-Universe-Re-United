package com.reunited.ccr;

import android.view.Surface;

public final class NativeBridge {
    static {
        System.loadLibrary("ccrboard");
    }

    public static native long nativeCreate(int width, int height, float dpi);
    public static native void nativeDestroy(long handle);
    public static native void nativeResize(long handle, int width, int height, float dpi);
    public static native boolean nativeLoadBoard(long handle, byte[] boardData);
    public static native boolean nativeReset(long handle, boolean clearArrows);
    public static native int nativeTouch(long handle, int[] ids, float[] xs, float[] ys,
                                         int[] phases, float[] pressures, int count, float dt);
    public static native int nativeBack(long handle);
    public static native int[] nativeStep(long handle, int turns);
    public static native int[] nativeStatus(long handle);
    public static native int[] nativeExtraStatus(long handle);
    public static native int nativeConsumeEvents(long handle);
    public static native int nativeSynthPcm(int eventMask, short[] out, int sampleRate);
    public static native boolean nativeRenderToSurface(long handle, Surface surface);
    public static native boolean nativeRenderToSurfaceEx(long handle, Surface surface, float interp);

    private NativeBridge() {}
}
