package android.opengl;

/** GLES 3.0 on the calling thread's current context, as android.opengl.GLES30: GLES20's
 *  calls plus the 3.0 ones Java renderers use (AVPro Video's vertex arrays). */
public class GLES30 extends GLES20 {
  public static final int GL_NUM_EXTENSIONS = 0x821d;
  GLES30() {}

  public static native String glGetStringi(int name, int index);
  // Sync objects are the driver's GLsync handles.
  public static native long glFenceSync(int condition, int flags);
  public static native int glClientWaitSync(long sync, int flags, long timeout);
  public static native void glWaitSync(long sync, int flags, long timeout);
  public static native void glDeleteSync(long sync);
  public static native void glBlitFramebuffer(int srcX0, int srcY0, int srcX1, int srcY1, int dstX0, int dstY0,
      int dstX1, int dstY1, int mask, int filter);
  // The bound GL_PIXEL_PACK_BUFFER receives the pixels, from offset.
  public static native void glReadPixels(int x, int y, int width, int height, int format, int type, int offset);
  // The mapping as a direct buffer, as AOSP's JNI returns it (big-endian until order() is called), or null.
  public static java.nio.Buffer glMapBufferRange(int target, int offset, int length, int access) {
    return mapBufferRange(target, offset, length, access);
  }
  private static native java.nio.ByteBuffer mapBufferRange(int target, int offset, int length, int access);
  public static native boolean glUnmapBuffer(int target);

  public static native void glBindVertexArray(int array);
  public static native void glReadBuffer(int mode);
  public static void glDrawBuffers(int n, int[] bufs, int offset) { vectors(0, 0, n, bufs, offset); }
  public static void glGenVertexArrays(int n, int[] arrays, int offset) { names(8, n, arrays, offset, "arrays"); }
  public static void glGenVertexArrays(int n, java.nio.IntBuffer arrays) { names(8, n, arrays, "arrays"); }
  public static void glDeleteVertexArrays(int n, int[] arrays, int offset) { names(12, n, arrays, offset, "arrays"); }
  public static void glDeleteVertexArrays(int n, java.nio.IntBuffer arrays) { names(12, n, arrays, "arrays"); }
}
