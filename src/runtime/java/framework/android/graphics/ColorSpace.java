package android.graphics;

// AOSP graphics/java/android/graphics/ColorSpace.java (API 26): the named color
// spaces as identities. Pixels are treated as sRGB throughout; no conversion is
// offered between spaces.
public abstract class ColorSpace {
  public enum Named {
    SRGB, LINEAR_SRGB, EXTENDED_SRGB, LINEAR_EXTENDED_SRGB, BT709, BT2020, DCI_P3, DISPLAY_P3, NTSC_1953, SMPTE_C,
    ADOBE_RGB, PRO_PHOTO_RGB, ACES, ACESCG, CIE_XYZ, CIE_LAB
  }
  public enum Model {
    RGB(3), XYZ(3), LAB(3), CMYK(4);
    private final int components;
    Model(int components) { this.components = components; }
    public int getComponentCount() { return components; }
  }
  private static final class Identity extends ColorSpace {
    Identity(Named named) { super(named.name(), model(named), named.ordinal()); }
    private static Model model(Named named) {
      return named == Named.CIE_XYZ ? Model.XYZ : named == Named.CIE_LAB ? Model.LAB : Model.RGB;
    }
  }
  private static final ColorSpace[] SPACES =
      java.util.Arrays.stream(Named.values()).map(Identity::new).toArray(ColorSpace[]::new);
  private final String name;
  private final Model model;
  private final int id;
  ColorSpace(String name, Model model, int id) { this.name = name; this.model = model; this.id = id; }
  public static ColorSpace get(Named name) { return SPACES[name.ordinal()]; }
  public String getName() { return name; }
  public int getId() { return id; }
  public Model getModel() { return model; }
  public int getComponentCount() { return model.getComponentCount(); }
  public boolean isSrgb() { return id == Named.SRGB.ordinal(); }
  public boolean isWideGamut() {
    return switch (Named.values()[id]) {
      case SRGB, LINEAR_SRGB, BT709, NTSC_1953, SMPTE_C -> false;
      default -> true;
    };
  }
  @Override public String toString() { return name + " (id=" + id + ", model=" + model + ")"; }
}
