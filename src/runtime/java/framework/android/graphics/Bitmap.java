package android.graphics;
public final class Bitmap implements android.os.Parcelable {
  public enum Config { ALPHA_8, RGB_565, ARGB_4444, ARGB_8888, RGBA_F16, HARDWARE }
  private final java.awt.image.BufferedImage image;  // null for a HARDWARE bitmap
  // A HARDWARE bitmap's own reference to the wrapped buffer, whose pixels may change.
  private final android.hardware.HardwareBuffer hardware;
  private final int width, height;
  private final boolean mutable;
  private boolean recycled;
  public Bitmap(java.awt.image.BufferedImage i) {
    this(i, true);
  }
  private Bitmap(java.awt.image.BufferedImage i, boolean mutable) {
    image = java.util.Objects.requireNonNull(i);
    this.mutable = mutable;
    hardware = null;
    width = i.getWidth();
    height = i.getHeight();
  }
  private Bitmap(android.hardware.HardwareBuffer buffer) {
    image = null;
    mutable = false;
    hardware = android.hardware.HardwareBuffer.ventureWrap(buffer.ventureNativeBuffer());
    width = buffer.getWidth();
    height = buffer.getHeight();
  }
  // API 29: a bitmap over the buffer itself, without a copy; pixels are read as sRGB.
  public static Bitmap wrapHardwareBuffer(android.hardware.HardwareBuffer hardwareBuffer, ColorSpace colorSpace) {
    if ((hardwareBuffer.getUsage() & android.hardware.HardwareBuffer.USAGE_GPU_SAMPLED_IMAGE) == 0)
      throw new IllegalArgumentException("usage flags must contain USAGE_GPU_SAMPLED_IMAGE.");
    int format = hardwareBuffer.getFormat();
    if (format != android.hardware.HardwareBuffer.RGBA_8888 && format != android.hardware.HardwareBuffer.RGBX_8888)
      throw new UnsupportedOperationException("HardwareBuffer bitmap format 0x" + Integer.toHexString(format));
    return new Bitmap(hardwareBuffer);
  }
  public Config getConfig() { return hardware != null ? Config.HARDWARE : Config.ARGB_8888; }
  // API 31.
  public android.hardware.HardwareBuffer getHardwareBuffer() {
    if (recycled) throw new IllegalStateException("Can't getHardwareBuffer from a recycled bitmap");
    if (hardware == null) throw new IllegalStateException("Bitmap does not have a HardwareBuffer");
    return android.hardware.HardwareBuffer.ventureWrap(hardware.ventureNativeBuffer());
  }
  // The wrapped buffer's handle, 0 for other bitmaps.
  long hardwareBuffer() { return hardware == null || recycled ? 0 : hardware.ventureNativeBuffer(); }
  // The pixels; a HARDWARE bitmap's are read from its buffer each time.
  java.awt.image.BufferedImage image() {
    if (hardware == null) return image;
    int[] pixels = com.venture.runtime.NativeHost.hardwareBufferPixels(hardware.ventureNativeBuffer());
    if (pixels == null)
      throw new UnsupportedOperationException("This HardwareBuffer's pixels cannot be read on the host");
    var copy = new java.awt.image.BufferedImage(width, height, java.awt.image.BufferedImage.TYPE_INT_ARGB);
    copy.getRaster().setDataElements(0, 0, width, height, pixels);
    return copy;
  }
  private void checkPixelAccess(String call) {
    if (recycled) throw new IllegalStateException("Can't call " + call + " on a recycled bitmap");
    if (hardware != null)
      throw new IllegalStateException("unable to " + call + ", pixel access is not supported on Config#HARDWARE bitmaps");
  }
  public int getWidth() {
    return width;
  }
  public int getHeight() {
    return height;
  }
  public boolean isRecycled() {
    return recycled;
  }
  public boolean isMutable() {
    return mutable;
  }
  public void recycle() {
    recycled = true;
    if (image != null) image.flush();
    if (hardware != null) hardware.close();
  }
  public int getPixel(int x, int y) {
    checkPixelAccess("getPixel()");
    return image.getRGB(x, y);
  }
  public void setPixel(int x, int y, int color) {
    if (recycled)
      throw new IllegalStateException("Bitmap recycled");
    if (!mutable)
      throw new IllegalStateException("Bitmap immutable");
    image.setRGB(x, y, color);
  }
  public void setPixels(int[] pixels, int offset, int stride, int x, int y, int width, int height) {
    if (recycled) throw new IllegalStateException("Bitmap recycled");
    if (!mutable) throw new IllegalStateException("Bitmap immutable");
    image.setRGB(x, y, width, height, pixels, offset, stride);
  }
  public static Bitmap createBitmap(int[] colors, int width, int height, Config config) {
    return createBitmap(colors, 0, width, width, height, config);
  }
  public static Bitmap createBitmap(
      int[] colors, int offset, int stride, int width, int height, Config config) {
    // AOSP graphics/java/android/graphics/Bitmap.java: color-array factories
    // copy into an immutable bitmap and allow a negative source row stride.
    if (width <= 0 || height <= 0 || Math.abs((long) stride) < width)
      throw new IllegalArgumentException("Invalid bitmap dimensions or stride");
    java.util.Objects.requireNonNull(colors);
    long lastRow = (long) offset + (long) (height - 1) * stride;
    if (offset < 0 || (long) offset + width > colors.length || lastRow < 0
        || lastRow + width > colors.length)
      throw new ArrayIndexOutOfBoundsException("Bitmap colors exceed array");
    Bitmap bitmap = createBitmap(width, height, config);
    bitmap.image.setRGB(0, 0, width, height, colors, offset, stride);
    return new Bitmap(bitmap.image, false);
  }
  public static Bitmap createBitmap(int width, int height, Config config) {
    if (config != Config.ARGB_8888)
      throw new UnsupportedOperationException("Bitmap config " + config);
    return new Bitmap(new java.awt.image.BufferedImage(
        width, height, java.awt.image.BufferedImage.TYPE_INT_ARGB));
  }
  public enum CompressFormat { JPEG, PNG, WEBP, WEBP_LOSSY, WEBP_LOSSLESS }
  // Host image writers: PNG and JPEG (quality applied). Java has no WebP writer,
  // so WebP requests write PNG rather than nothing.
  public boolean compress(CompressFormat format, int quality, java.io.OutputStream stream) {
    if (recycled) throw new IllegalStateException("Can't compress a recycled bitmap");
    if (quality < 0 || quality > 100) throw new IllegalArgumentException("quality must be 0..100");
    java.util.Objects.requireNonNull(stream);
    try {
      if (format != CompressFormat.JPEG) return javax.imageio.ImageIO.write(image(), "png", stream);
      // JPEG has no alpha: Android composites onto black.
      var rgb = new java.awt.image.BufferedImage(getWidth(), getHeight(), java.awt.image.BufferedImage.TYPE_INT_RGB);
      var g = rgb.createGraphics();
      try { g.drawImage(image(), 0, 0, null); } finally { g.dispose(); }
      var writer = javax.imageio.ImageIO.getImageWritersByFormatName("jpeg").next();
      var params = writer.getDefaultWriteParam();
      params.setCompressionMode(javax.imageio.ImageWriteParam.MODE_EXPLICIT);
      params.setCompressionQuality(quality / 100f);
      try (var out = javax.imageio.ImageIO.createImageOutputStream(stream)) {
        writer.setOutput(out);
        writer.write(null, new javax.imageio.IIOImage(rgb, null, null), params);
      } finally {
        writer.dispose();
      }
      return true;
    } catch (java.io.IOException e) {
      return false;
    }
  }
  private int density = 160;
  public void setDensity(int density) { this.density = density; }
  public int getDensity() { return density; }
  public static Bitmap createScaledBitmap(Bitmap src, int width, int height, boolean filter) {
    if (width <= 0 || height <= 0) throw new IllegalArgumentException("width and height must be > 0");
    var scaled = new java.awt.image.BufferedImage(width, height, java.awt.image.BufferedImage.TYPE_INT_ARGB);
    var g = scaled.createGraphics();
    try {
      g.setRenderingHint(java.awt.RenderingHints.KEY_INTERPOLATION, filter
          ? java.awt.RenderingHints.VALUE_INTERPOLATION_BILINEAR : java.awt.RenderingHints.VALUE_INTERPOLATION_NEAREST_NEIGHBOR);
      g.drawImage(src.image(), 0, 0, width, height, null);
    } finally {
      g.dispose();
    }
    var result = new Bitmap(scaled);
    result.density = src.density;
    return result;
  }
  // ARGB_8888 pixels in Android's memory order: R, G, B, A bytes, premultiplied.
  public void copyPixelsFromBuffer(java.nio.Buffer src) {
    checkPixelAccess("copyPixelsFromBuffer()");
    if (!mutable) throw new IllegalStateException("Bitmap is immutable");
    int w = getWidth(), h = getHeight();
    if (!(src instanceof java.nio.ByteBuffer bytes)) throw new RuntimeException("unsupported Buffer subclass");
    if (bytes.remaining() < (long) w * h * 4) throw new RuntimeException("Buffer not large enough for pixels");
    int[] row = new int[w];
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        int r = bytes.get() & 255, g = bytes.get() & 255, b = bytes.get() & 255, a = bytes.get() & 255;
        if (a != 0 && a != 255) {
          r = Math.min(255, (r * 255 + a / 2) / a);
          g = Math.min(255, (g * 255 + a / 2) / a);
          b = Math.min(255, (b * 255 + a / 2) / a);
        }
        row[x] = (a << 24) | (r << 16) | (g << 8) | b;
      }
      image.setRGB(0, y, w, 1, row, 0, w);
    }
  }
  public void copyPixelsToBuffer(java.nio.Buffer dst) {
    checkPixelAccess("copyPixelsToBuffer()");
    int w = getWidth(), h = getHeight();
    if (!(dst instanceof java.nio.ByteBuffer bytes)) throw new RuntimeException("unsupported Buffer subclass");
    if (bytes.remaining() < w * h * 4) throw new RuntimeException("Buffer not large enough for pixels");
    int[] row = new int[w];
    for (int y = 0; y < h; ++y) {
      image.getRGB(0, y, w, 1, row, 0, w);
      for (int p : row) {
        int a = p >>> 24;
        bytes.put((byte) (((p >> 16) & 255) * a / 255)).put((byte) (((p >> 8) & 255) * a / 255))
            .put((byte) ((p & 255) * a / 255)).put((byte) a);
      }
    }
  }
  // AOSP Bitmap is Parcelable (shared-element snapshots carry one in a Bundle). The
  // in-process Parcel carries the size, mutability, density and ARGB pixels.
  public int describeContents() { return 0; }
  public void writeToParcel(android.os.Parcel out, int flags) {
    if (recycled) throw new IllegalStateException("Can't parcel a recycled bitmap");
    int w = getWidth(), h = getHeight();
    int[] pixels = image().getRGB(0, 0, w, h, null, 0, w);
    var bytes = java.nio.ByteBuffer.allocate(pixels.length * 4);
    bytes.asIntBuffer().put(pixels);
    out.writeInt(w);
    out.writeInt(h);
    out.writeInt(mutable ? 1 : 0);
    out.writeInt(density);
    out.writeByteArray(bytes.array());
  }
  public static final android.os.Parcelable.Creator<Bitmap> CREATOR = new android.os.Parcelable.Creator<>() {
    public Bitmap createFromParcel(android.os.Parcel in) {
      int w = in.readInt(), h = in.readInt();
      boolean mutable = in.readInt() != 0;
      int density = in.readInt();
      int[] pixels = new int[w * h];
      java.nio.ByteBuffer.wrap(in.createByteArray()).asIntBuffer().get(pixels);
      var image = new java.awt.image.BufferedImage(w, h, java.awt.image.BufferedImage.TYPE_INT_ARGB);
      image.setRGB(0, 0, w, h, pixels, 0, w);
      var bitmap = new Bitmap(image, mutable);
      bitmap.density = density;
      return bitmap;
    }
    public Bitmap[] newArray(int size) { return new Bitmap[size]; }
  };
}
