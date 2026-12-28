// ParaView like look: light Qt palette, sans font, monospace editor.
#include "app.hh"
#include <span>
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace fields {

const char *colormapNames[3] = {"Viridis", "Cool to Warm", "Grayscale"};

namespace {
ImFont *g_mono = nullptr;

float toLinear(float c) {
  return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

const char *firstExisting(std::initializer_list<const char *> paths) {
  for (const char *p : paths)
    if (std::filesystem::exists(p))
      return p;
  return nullptr;
}
} // namespace

ImFont *monoFont() { return g_mono; }

ImVec4 srgbV(float r, float g, float b, float a) {
  return ImVec4(toLinear(r), toLinear(g), toLinear(b), a);
}

ImU32 srgb(float r, float g, float b, float a) {
  return ImGui::ColorConvertFloat4ToU32(srgbV(r, g, b, a));
}

ImVec4 colormap(int map, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  if (map == 1) { // cool to warm, as in field.frag
    const float blue[3] = {0.23f, 0.30f, 0.75f}, white[3] = {0.87f, 0.87f, 0.87f},
                red[3] = {0.71f, 0.02f, 0.15f};
    const float *a = t < 0.5f ? blue : white, *b = t < 0.5f ? white : red;
    const float s = t < 0.5f ? t * 2 : t * 2 - 1;
    return ImVec4(a[0] + s * (b[0] - a[0]), a[1] + s * (b[1] - a[1]),
                  a[2] + s * (b[2] - a[2]), 1);
  }
  if (map == 2)
    return ImVec4(t, t, t, 1);
  // viridis polynomial fit, as in field.frag
  const float c[7][3] = {
      {0.2777273272234177f, 0.005407344544966578f, 0.3340998053353061f},
      {0.1050930431085774f, 1.404613529898575f, 1.384590162594685f},
      {-0.3308618287255563f, 0.214847559468213f, 0.09509516302823659f},
      {-4.634230498983486f, -5.799100973351585f, -19.33244095627987f},
      {6.228269936347081f, 14.17993336680509f, 56.69055260068105f},
      {4.776384997670288f, -13.74514537774601f, -65.35303263337234f},
      {-5.435455855934631f, 4.645852612178535f, 26.3124352495832f}};
  float rgb[3];
  for (int k = 0; k < 3; k++) {
    float v = c[6][k];
    for (int i = 5; i >= 0; i--)
      v = c[i][k] + t * v;
    rgb[k] = std::clamp(v, 0.0f, 1.0f);
  }
  return ImVec4(rgb[0], rgb[1], rgb[2], 1);
}

void loadFonts() {
  ImGuiIO &io = ImGui::GetIO();
  const char *sans = firstExisting({"/usr/share/fonts/noto/NotoSans-Regular.ttf",
                                    "/usr/share/fonts/TTF/DejaVuSans.ttf",
                                    "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
                                    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"});
  const char *mono = firstExisting({"/usr/share/fonts/TTF/JetBrainsMonoNerdFont-Regular.ttf",
                                    "/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf",
                                    "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
                                    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"});
  if (sans)
    io.Fonts->AddFontFromFileTTF(sans, 15.0f);
  else
    io.Fonts->AddFontDefault();
  g_mono = mono ? io.Fonts->AddFontFromFileTTF(mono, 14.0f) : nullptr;
  ImGui::GetStyle().FontSizeBase = 15.0f;
}

void themeClearColor(bool dark, float out[3]) {
  // ParaView's blue grey background, or a dark neutral one
  const float light[3] = {0.32f, 0.34f, 0.43f}, night[3] = {0.13f, 0.14f, 0.17f};
  for (int i = 0; i < 3; i++)
    out[i] = dark ? night[i] : light[i];
}

namespace {

struct C {
  ImGuiCol id;
  float r, g, b, a;
};

// Qt "Fusion" like dark palette (sRGB)
const C darkColors[] = {
    {ImGuiCol_Text, 0.88f, 0.88f, 0.88f, 1},
    {ImGuiCol_TextDisabled, 0.52f, 0.52f, 0.54f, 1},
    {ImGuiCol_WindowBg, 0.18f, 0.18f, 0.19f, 1},
    {ImGuiCol_ChildBg, 0, 0, 0, 0},
    {ImGuiCol_PopupBg, 0.16f, 0.16f, 0.17f, 1},
    {ImGuiCol_Border, 0.32f, 0.32f, 0.34f, 1},
    {ImGuiCol_BorderShadow, 0, 0, 0, 0},
    {ImGuiCol_FrameBg, 0.12f, 0.12f, 0.13f, 1},
    {ImGuiCol_FrameBgHovered, 0.17f, 0.21f, 0.26f, 1},
    {ImGuiCol_FrameBgActive, 0.19f, 0.26f, 0.34f, 1},
    {ImGuiCol_TitleBg, 0.15f, 0.15f, 0.16f, 1},
    {ImGuiCol_TitleBgActive, 0.17f, 0.22f, 0.28f, 1},
    {ImGuiCol_TitleBgCollapsed, 0.15f, 0.15f, 0.16f, 1},
    {ImGuiCol_MenuBarBg, 0.15f, 0.15f, 0.16f, 1},
    {ImGuiCol_ScrollbarBg, 0.14f, 0.14f, 0.15f, 1},
    {ImGuiCol_ScrollbarGrab, 0.32f, 0.32f, 0.34f, 1},
    {ImGuiCol_ScrollbarGrabHovered, 0.40f, 0.40f, 0.42f, 1},
    {ImGuiCol_ScrollbarGrabActive, 0.48f, 0.48f, 0.50f, 1},
    {ImGuiCol_CheckMark, 0.35f, 0.65f, 0.90f, 1},
    {ImGuiCol_SliderGrab, 0.30f, 0.58f, 0.84f, 1},
    {ImGuiCol_SliderGrabActive, 0.40f, 0.68f, 0.92f, 1},
    {ImGuiCol_Button, 0.25f, 0.25f, 0.27f, 1},
    {ImGuiCol_ButtonHovered, 0.24f, 0.33f, 0.43f, 1},
    {ImGuiCol_ButtonActive, 0.22f, 0.40f, 0.58f, 1},
    {ImGuiCol_Header, 0.20f, 0.36f, 0.53f, 1},
    {ImGuiCol_HeaderHovered, 0.24f, 0.33f, 0.43f, 1},
    {ImGuiCol_HeaderActive, 0.22f, 0.40f, 0.58f, 1},
    {ImGuiCol_Separator, 0.30f, 0.30f, 0.32f, 1},
    {ImGuiCol_SeparatorHovered, 0.30f, 0.58f, 0.84f, 1},
    {ImGuiCol_SeparatorActive, 0.30f, 0.58f, 0.84f, 1},
    {ImGuiCol_ResizeGrip, 0, 0, 0, 0},
    {ImGuiCol_ResizeGripHovered, 0.30f, 0.58f, 0.84f, 0.5f},
    {ImGuiCol_ResizeGripActive, 0.30f, 0.58f, 0.84f, 0.8f},
    {ImGuiCol_Tab, 0.15f, 0.15f, 0.16f, 1},
    {ImGuiCol_TabHovered, 0.24f, 0.24f, 0.26f, 1},
    {ImGuiCol_TabSelected, 0.18f, 0.18f, 0.19f, 1},
    {ImGuiCol_TabSelectedOverline, 0.30f, 0.58f, 0.84f, 1},
    {ImGuiCol_TabDimmed, 0.15f, 0.15f, 0.16f, 1},
    {ImGuiCol_TabDimmedSelected, 0.18f, 0.18f, 0.19f, 1},
    {ImGuiCol_TabDimmedSelectedOverline, 0.40f, 0.40f, 0.42f, 1},
    {ImGuiCol_DockingPreview, 0.30f, 0.58f, 0.84f, 0.35f},
    {ImGuiCol_DockingEmptyBg, 0.13f, 0.14f, 0.17f, 1},
    {ImGuiCol_TableHeaderBg, 0.22f, 0.22f, 0.24f, 1},
    {ImGuiCol_TableBorderStrong, 0.32f, 0.32f, 0.34f, 1},
    {ImGuiCol_TableBorderLight, 0.26f, 0.26f, 0.28f, 1},
    {ImGuiCol_TableRowBg, 0.15f, 0.15f, 0.16f, 1},
    {ImGuiCol_TableRowBgAlt, 0.17f, 0.17f, 0.18f, 1},
    {ImGuiCol_TextSelectedBg, 0.30f, 0.58f, 0.84f, 0.40f},
    {ImGuiCol_NavCursor, 0.30f, 0.58f, 0.84f, 1},
    {ImGuiCol_ModalWindowDimBg, 0, 0, 0, 0.5f},
};

} // namespace

void applyTheme(bool dark) {
  ImGuiStyle &style = ImGui::GetStyle();
  if (dark)
    ImGui::StyleColorsDark(&style);
  else
    ImGui::StyleColorsLight(&style);
  style.WindowPadding = ImVec2(8, 6);
  style.FramePadding = ImVec2(6, 3);
  style.ItemSpacing = ImVec2(6, 4);
  style.ItemInnerSpacing = ImVec2(5, 4);
  style.IndentSpacing = 16;
  style.ScrollbarSize = 13;
  style.GrabMinSize = 9;
  style.WindowRounding = 0;
  style.ChildRounding = 2;
  style.FrameRounding = 2;
  style.PopupRounding = 2;
  style.ScrollbarRounding = 3;
  style.GrabRounding = 2;
  style.TabRounding = 2;
  style.WindowBorderSize = 1;
  style.FrameBorderSize = 1;
  style.PopupBorderSize = 1;
  style.TabBorderSize = 0;
  style.DockingSeparatorSize = 3;
  style.WindowMenuButtonPosition = ImGuiDir_None;

  // Qt "Fusion" like light palette (sRGB, converted below)
  const float bg = 0.937f, panel = 0.965f, border = 0.70f;
  const C colors[] = {
      {ImGuiCol_Text, 0.08f, 0.08f, 0.08f, 1},
      {ImGuiCol_TextDisabled, 0.47f, 0.47f, 0.47f, 1},
      {ImGuiCol_WindowBg, panel, panel, panel, 1},
      {ImGuiCol_ChildBg, 1, 1, 1, 0},
      {ImGuiCol_PopupBg, 0.99f, 0.99f, 0.99f, 1},
      {ImGuiCol_Border, border, border, border, 1},
      {ImGuiCol_BorderShadow, 0, 0, 0, 0},
      {ImGuiCol_FrameBg, 1, 1, 1, 1},
      {ImGuiCol_FrameBgHovered, 0.93f, 0.96f, 0.99f, 1},
      {ImGuiCol_FrameBgActive, 0.86f, 0.92f, 0.98f, 1},
      {ImGuiCol_TitleBg, bg, bg, bg, 1},
      {ImGuiCol_TitleBgActive, 0.86f, 0.90f, 0.95f, 1},
      {ImGuiCol_TitleBgCollapsed, bg, bg, bg, 1},
      {ImGuiCol_MenuBarBg, bg, bg, bg, 1},
      {ImGuiCol_ScrollbarBg, 0.92f, 0.92f, 0.92f, 1},
      {ImGuiCol_ScrollbarGrab, 0.75f, 0.75f, 0.75f, 1},
      {ImGuiCol_ScrollbarGrabHovered, 0.62f, 0.62f, 0.62f, 1},
      {ImGuiCol_ScrollbarGrabActive, 0.50f, 0.50f, 0.50f, 1},
      {ImGuiCol_CheckMark, 0.19f, 0.55f, 0.78f, 1},
      {ImGuiCol_SliderGrab, 0.19f, 0.55f, 0.78f, 1},
      {ImGuiCol_SliderGrabActive, 0.13f, 0.45f, 0.68f, 1},
      {ImGuiCol_Button, 0.90f, 0.90f, 0.90f, 1},
      {ImGuiCol_ButtonHovered, 0.85f, 0.92f, 0.98f, 1},
      {ImGuiCol_ButtonActive, 0.74f, 0.85f, 0.95f, 1},
      {ImGuiCol_Header, 0.75f, 0.86f, 0.96f, 1},
      {ImGuiCol_HeaderHovered, 0.85f, 0.92f, 0.98f, 1},
      {ImGuiCol_HeaderActive, 0.68f, 0.82f, 0.95f, 1},
      {ImGuiCol_Separator, 0.78f, 0.78f, 0.78f, 1},
      {ImGuiCol_SeparatorHovered, 0.19f, 0.55f, 0.78f, 1},
      {ImGuiCol_SeparatorActive, 0.19f, 0.55f, 0.78f, 1},
      {ImGuiCol_ResizeGrip, 0, 0, 0, 0},
      {ImGuiCol_ResizeGripHovered, 0.19f, 0.55f, 0.78f, 0.5f},
      {ImGuiCol_ResizeGripActive, 0.19f, 0.55f, 0.78f, 0.8f},
      {ImGuiCol_Tab, 0.88f, 0.88f, 0.88f, 1},
      {ImGuiCol_TabHovered, 0.97f, 0.97f, 0.97f, 1},
      {ImGuiCol_TabSelected, panel, panel, panel, 1},
      {ImGuiCol_TabSelectedOverline, 0.19f, 0.55f, 0.78f, 1},
      {ImGuiCol_TabDimmed, 0.88f, 0.88f, 0.88f, 1},
      {ImGuiCol_TabDimmedSelected, panel, panel, panel, 1},
      {ImGuiCol_TabDimmedSelectedOverline, 0.70f, 0.70f, 0.70f, 1},
      {ImGuiCol_DockingPreview, 0.19f, 0.55f, 0.78f, 0.35f},
      {ImGuiCol_DockingEmptyBg, 0.32f, 0.34f, 0.43f, 1},
      {ImGuiCol_TableHeaderBg, 0.90f, 0.90f, 0.90f, 1},
      {ImGuiCol_TableBorderStrong, 0.75f, 0.75f, 0.75f, 1},
      {ImGuiCol_TableBorderLight, 0.85f, 0.85f, 0.85f, 1},
      {ImGuiCol_TableRowBg, 1, 1, 1, 1},
      {ImGuiCol_TableRowBgAlt, 0.96f, 0.96f, 0.96f, 1},
      {ImGuiCol_TextSelectedBg, 0.19f, 0.55f, 0.78f, 0.35f},
      {ImGuiCol_NavCursor, 0.19f, 0.55f, 0.78f, 1},
      {ImGuiCol_ModalWindowDimBg, 0.2f, 0.2f, 0.2f, 0.35f},
  };
  for (const C &c : dark ? std::span<const C>(darkColors) : std::span<const C>(colors))
    style.Colors[c.id] = srgbV(c.r, c.g, c.b, c.a);
}

} // namespace fields
