package com.unity3d.player;

import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.view.InputEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.widget.FrameLayout;

/** Compile-only stub for UnityPlayer; never packaged into game_classes.dex. */
public class UnityPlayer extends FrameLayout {
    public UnityPlayer(Context context, IUnityPlayerLifecycleEvents events) {
        super(context);
    }
    public void newIntent(Intent intent) {}
    public void destroy() {}
    public void pause() {}
    public void resume() {}
    public void lowMemory() {}
    public void configurationChanged(Configuration config) {}
    public void windowFocusChanged(boolean hasFocus) {}
    public boolean injectEvent(InputEvent event) { return false; }
    @Override public boolean onKeyUp(int keyCode, KeyEvent event) { return false; }
    @Override public boolean onKeyDown(int keyCode, KeyEvent event) { return false; }
    @Override public boolean onTouchEvent(MotionEvent event) { return false; }
    @Override public boolean onGenericMotionEvent(MotionEvent event) { return false; }
}
