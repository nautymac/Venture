package android.opengl;

/** AOSP opengl/java/android/opengl/EGLExt.java (API 18): the Android and KHR EGL extensions Java renderers use. */
public final class EGLExt {
  public static final int EGL_CONTEXT_MAJOR_VERSION_KHR = 0x3098, EGL_CONTEXT_MINOR_VERSION_KHR = 0x30fb,
      EGL_CONTEXT_FLAGS_KHR = 0x30fc, EGL_OPENGL_ES3_BIT_KHR = 0x0040, EGL_RECORDABLE_ANDROID = 0x3142;
  private EGLExt() {}

  public static boolean eglPresentationTimeANDROID(EGLDisplay display, EGLSurface surface, long timeNs) {
    return EGL14.presentationTime(EGL14.handle(display), EGL14.handle(surface), timeNs);
  }
}
