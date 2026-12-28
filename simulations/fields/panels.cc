// ParaView like layout: menu bar, toolbar, docked panels around the render
// view, color legend and orientation axes in the view, vim like status line.
#include "app.hh"
#include "api/fvm/mesh_loader.hh"
#include <Kokkos_Core.hpp>
#include <algorithm>
#include <cmath>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace fields {

namespace {

const char *panelTitles[6] = {"Pipeline Browser", "View", "Properties",
                              "Information", "Script###Functions", "Time"};

ImVec4 locationColor(std::optional<fvm::Location> loc) {
  if (!loc)
    return srgbV(0.45f, 0.45f, 0.45f);
  switch (*loc) {
  case fvm::LocationCell:
    return srgbV(0.20f, 0.45f, 0.80f);
  case fvm::LocationFace:
    return srgbV(0.25f, 0.60f, 0.30f);
  case fvm::LocationEdge:
    return srgbV(0.90f, 0.55f, 0.10f);
  case fvm::LocationNode:
    return srgbV(0.60f, 0.35f, 0.70f);
  }
  return srgbV(0.45f, 0.45f, 0.45f);
}

void keyHint(const std::string &keys) {
  if (keys.empty())
    return;
  ImGui::SetItemTooltip("%s", formatKeys(keys).c_str());
}

// Small filled marker (location of a function) before the next item
void marker(ImVec4 color, bool square = false) {
  const float h = ImGui::GetTextLineHeight();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 c(p.x + h * 0.5f, p.y + h * 0.5f + 1);
  if (square)
    dl->AddRectFilled(ImVec2(c.x - 4, c.y - 4), ImVec2(c.x + 4, c.y + 4),
                      ImGui::ColorConvertFloat4ToU32(color), 1);
  else
    dl->AddCircleFilled(c, 4.5f, ImGui::ColorConvertFloat4ToU32(color));
  ImGui::Dummy(ImVec2(h, h));
  ImGui::SameLine(0, 2);
}

void colormapPreview(int map, ImVec2 size) {
  const ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const int slices = 32;
  for (int i = 0; i < slices; i++) {
    ImVec4 a = colormap(map, i / float(slices)), b = colormap(map, (i + 1) / float(slices));
    dl->AddRectFilledMultiColor(
        ImVec2(p.x + size.x * i / slices, p.y), ImVec2(p.x + size.x * (i + 1) / slices, p.y + size.y),
        srgb(a.x, a.y, a.z), srgb(b.x, b.y, b.z), srgb(b.x, b.y, b.z), srgb(a.x, a.y, a.z));
  }
  dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), srgb(0.5f, 0.5f, 0.5f));
  ImGui::Dummy(size);
}

std::string valueText(const fvm::Val &v, fvm::ValueType type) {
  char buf[96];
  if (type == fvm::ValueType::Scalar)
    std::snprintf(buf, sizeof buf, "%.6g", v.x);
  else
    std::snprintf(buf, sizeof buf, "(%.4g, %.4g, %.4g)", v.x, v.y, v.z);
  return buf;
}

const char *components[] = {"Magnitude", "X", "Y", "Z"};

} // namespace

// ---------------------------------------------------------------- menus ---

void App::drawMenuBar() {
  if (!ImGui::BeginMainMenuBar())
    return;
  const char *menus[][2] = {{"File", "File"},       {"View", "View"},
                            {"Display", "Display"}, {"Filters", "Filters"},
                            {"Script", "Script"}, {"Time", "Time"},
                            {"Help", "General"}};
  for (auto &m : menus) {
    if (!ImGui::BeginMenu(m[0]))
      continue;
    std::string last;
    for (auto &a : actions) {
      if (a.category != m[1] || a.label == last)
        continue;
      last = a.label;
      if (a.label.rfind("Panel: ", 0) == 0)
        continue; // submenu below
      const bool checked = a.checked && a.checked();
      if (ImGui::MenuItem(a.label.c_str(), formatKeys(a.keys).c_str(), checked))
        execute(a);
      if (a.label == "Reset layout") {
        if (ImGui::BeginMenu("Panels")) {
          for (auto &p : actions)
            if (p.label.rfind("Panel: ", 0) == 0 &&
                ImGui::MenuItem(p.label.substr(7).c_str(), formatKeys(p.keys).c_str(),
                                p.checked()))
              execute(p);
          ImGui::EndMenu();
        }
      }
    }
    if (std::string(m[0]) == "Help") {
      ImGui::Separator();
      ImGui::MenuItem("Syntax help", formatKeys("g?").c_str(), &showSyntax);
    }
    ImGui::EndMenu();
  }
  ImGui::EndMainMenuBar();
}

// -------------------------------------------------------------- toolbar ---

void App::drawToolbar() {
  ImGuiViewport *vp = ImGui::GetMainViewport();
  const float height = ImGui::GetFrameHeight() + 10;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 5));
  const bool open = ImGui::BeginViewportSideBar(
      "##toolbar", vp, ImGuiDir_Up, height,
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
          ImGuiWindowFlags_NoTitleBar);
  ImGui::PopStyleVar();
  if (!open) {
    ImGui::End();
    return;
  }
  auto &s = settings();
  auto button = [&](const char *label, const char *keys, bool active = false) {
    if (active)
      ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Header));
    const bool res = ImGui::Button(label);
    if (active)
      ImGui::PopStyleColor();
    keyHint(keys);
    ImGui::SameLine();
    return res;
  };
  auto separator = [] {
    ImGui::SameLine(0, 4);
    ImGui::TextDisabled("|");
    ImGui::SameLine(0, 4);
  };

  if (button("Open", "<C-o>"))
    openPalette(PaletteMode::Files);
  if (button("Reload", "gR") && !meshPath.empty())
    loadMesh(meshPath);
  separator();

  // Active variable (ParaView's coloring toolbar)
  ImGui::SetNextItemWidth(140);
  if (ImGui::BeginCombo("##function", program.mainName.c_str())) {
    for (auto &name : program.exportNames())
      if (ImGui::Selectable(name.c_str(), name == program.mainName)) {
        program.selectMain(name);
        goToTime(shownTime);
        needsDisplay = true;
      }
    ImGui::EndCombo();
  }
  ImGui::SetItemTooltip("Export displayed (n / p)");
  ImGui::SameLine();
  if (world && world->view.getResult() &&
      world->view.getResult()->type == fvm::ValueType::Vector) {
    ImGui::SetNextItemWidth(100);
    if (ImGui::Combo("##component", &s.component, components, 4))
      redisplay();
    ImGui::SetItemTooltip("Component (g v)");
    ImGui::SameLine();
  }
  ImGui::SetNextItemWidth(120);
  if (ImGui::Combo("##colormap", &s.colormap, colormapNames, 3))
    redisplay();
  ImGui::SetItemTooltip("Colormap (m / M)");
  ImGui::SameLine();
  if (button("Rescale", "u")) {
    s.autoRange = true;
    redisplay();
  }
  ImGui::SetNextItemWidth(160);
  int representation = s.showEdges ? 1 : 0;
  const char *representations[] = {"Surface", "Surface With Edges"};
  if (ImGui::Combo("##representation", &representation, representations, 2)) {
    s.showEdges = representation == 1;
    redisplay();
  }
  ImGui::SetItemTooltip("Representation (e)");
  separator();

  // Camera
  if (button("Reset", "r"))
    resetCamera();
  static const char *axes[] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
  static const char *axisKeys[] = {"x", "X", "y", "Y", "z", "Z"};
  for (int i = 0; i < 6; i++)
    if (button(axes[i], axisKeys[i], axisView == i + 1))
      viewFromAxis(i + 1);
  if (button("Iso", "gi"))
    isometricView();
  if (button(scene.camera.is2D ? "2D" : "3D", "v", scene.camera.is2D))
    toggle2D();
  separator();

  // Time
  if (button("|<", "0"))
    goToStep(0);
  if (button("<", ",")) {
    playing = false;
    goToStep(step > 0 ? step - 1 : 0);
  }
  if (button(playing ? "Pause###play" : "Play###play", "t", playing))
    playing = !playing;
  if (button(">", ".")) {
    playing = false;
    goToStep(step + 1);
  }
  if (button(">|", "$"))
    goToStep(lastStep());
  if (program.running()) {
    if (button("Pause script###script", "<Esc>"))
      togglePause();
  } else if (program.paused && program.started()) {
    if (button("Resume script###script", "gs"))
      togglePause();
  }
  if (button("Run###run", "<CR>"))
    runScript();
  ImGui::Text("t = %.4g", shownTime);
  ImGui::End();
}

// ------------------------------------------------------------ status bar ---

void App::drawStatusBar() {
  ImGuiViewport *vp = ImGui::GetMainViewport();
  const float height = ImGui::GetFrameHeight() + 4;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 2));
  const bool open = ImGui::BeginViewportSideBar(
      "##statusbar", vp, ImGuiDir_Down, height,
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
          ImGuiWindowFlags_NoTitleBar);
  ImGui::PopStyleVar();
  if (!open) {
    ImGui::End();
    return;
  }
  // Mode badge, as in vim's status line
  const char *modeName = mode == Mode::Insert    ? " INSERT "
                         : mode == Mode::Palette ? " COMMAND "
                                                 : " NORMAL ";
  const ImVec4 modeColor = mode == Mode::Insert    ? srgbV(0.25f, 0.60f, 0.30f)
                           : mode == Mode::Palette ? srgbV(0.80f, 0.50f, 0.10f)
                                                   : srgbV(0.19f, 0.47f, 0.72f);
  ImDrawList *dl = ImGui::GetWindowDrawList();
  ImGui::PushFont(monoFont(), 0.0f);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 size = ImGui::CalcTextSize(modeName);
  dl->AddRectFilled(ImVec2(p.x, p.y - 2), ImVec2(p.x + size.x, p.y + size.y + 4),
                    ImGui::ColorConvertFloat4ToU32(modeColor));
  ImGui::PushStyleColor(ImGuiCol_Text, srgbV(1, 1, 1));
  ImGui::TextUnformatted(modeName);
  ImGui::PopStyleColor();
  ImGui::SameLine(0, 8);
  if (scene.camera.is2D) {
    ImGui::TextUnformatted("2D");
    ImGui::SameLine(0, 8);
  }
  if (!pending.empty()) {
    ImGui::Text("%s", formatKeys(pending).c_str());
    ImGui::SameLine(0, 8);
  }
  ImGui::PopFont();
  if (ImGui::GetTime() - messageTime < 5.0)
    ImGui::TextUnformatted(message.c_str());
  else
    ImGui::TextDisabled("Ctrl+Space: commands   ?: shortcuts   i: edit the script");

  // Right part
  char right[256];
  std::string progress;
  if (program.running())
    progress = "running line " + std::to_string(program.runtime->currentLine()) + "   ";
  else if (program.paused && program.started())
    progress = "paused at line " + std::to_string(program.runtime->currentLine()) + "   ";
  std::snprintf(right, sizeof right, "%sframe %zu/%zu   %.0f FPS   Kokkos %s  ",
                progress.c_str(), frameCount() ? step + 1 : 0, frameCount(), ImGui::GetIO().Framerate,
                Kokkos::DefaultExecutionSpace::name());
  const float w = ImGui::CalcTextSize(right).x;
  ImGui::SameLine(ImGui::GetWindowWidth() - w);
  ImGui::TextUnformatted(right);
  ImGui::End();
}

// ------------------------------------------------------------- dockspace ---

void App::drawDockspace() {
  ImGuiViewport *vp = ImGui::GetMainViewport();
  const ImGuiID id = ImGui::DockSpaceOverViewport(
      ImGui::GetID("MainDockSpace"), vp, ImGuiDockNodeFlags_PassthruCentralNode);
  ImGuiDockNode *node = ImGui::DockBuilderGetNode(id);
  if (resetLayout || node == nullptr || !node->IsSplitNode()) {
    resetLayout = false;
    ImGui::DockBuilderRemoveNode(id);
    ImGui::DockBuilderAddNode(id, int(ImGuiDockNodeFlags_DockSpace) |
                                      ImGuiDockNodeFlags_PassthruCentralNode);
    ImGui::DockBuilderSetNodeSize(id, vp->WorkSize);
    ImGuiID left, center, leftTop, leftBottom, pipeline, view, bottom, main, functions,
        time;
    ImGui::DockBuilderSplitNode(id, ImGuiDir_Left, 0.24f, &left, &center);
    ImGui::DockBuilderSplitNode(left, ImGuiDir_Up, 0.45f, &leftTop, &leftBottom);
    ImGui::DockBuilderSplitNode(leftTop, ImGuiDir_Up, 0.48f, &pipeline, &view);
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.32f, &bottom, &main);
    ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Left, 0.62f, &functions, &time);
    ImGui::DockBuilderDockWindow(panelTitles[0], pipeline);
    ImGui::DockBuilderDockWindow(panelTitles[1], view);
    ImGui::DockBuilderDockWindow(panelTitles[2], leftBottom);
    ImGui::DockBuilderDockWindow(panelTitles[3], leftBottom);
    ImGui::DockBuilderDockWindow(panelTitles[4], functions);
    ImGui::DockBuilderDockWindow(panelTitles[5], time);
    ImGui::DockBuilderFinish(id);
    panelOpen.fill(true);
    showPanels = true;
  }
  // Render view: the central node (or the whole work area without panels)
  viewPos = vp->WorkPos;
  viewSize = vp->WorkSize;
  if (showPanels)
    if (ImGuiDockNode *central = ImGui::DockBuilderGetCentralNode(id)) {
      viewPos = central->Pos;
      viewSize = central->Size;
    }
}

// -------------------------------------------------------------- pipeline ---

void App::drawPipeline() {
  if (!ImGui::Begin(panelTitles[0], &panelOpen[0])) {
    ImGui::End();
    return;
  }
  const ImGuiTreeNodeFlags open = ImGuiTreeNodeFlags_DefaultOpen |
                                  ImGuiTreeNodeFlags_SpanAvailWidth;
  if (!world)
    ImGui::TextDisabled("No mesh: g b generates one, Ctrl+O opens a file");
  else if (ImGui::TreeNodeEx("builtin:", open)) {
    marker(srgbV(0.55f, 0.55f, 0.55f), true);
    if (ImGui::TreeNodeEx(world->name.c_str(), open)) {
      // What the script exported: the viewer shows one of them
      for (const auto &name : program.exportNames()) {
        const fvm::Export *e = program.find(name);
        if (!e)
          continue;
        ImGui::PushID(name.c_str());
        marker(locationColor(e->location), false);
        std::string kind = e->location ? fvm::locationName(*e->location) : "single";
        if (e->type == fvm::ValueType::Vector)
          kind += " vector";
        if (e->frames.size() > 1)
          kind += "  " + std::to_string(e->frames.size()) + " frames";
        if (ImGui::Selectable(name.c_str(), name == program.mainName,
                              ImGuiSelectableFlags_SpanAvailWidth)) {
          program.selectMain(name);
          goToTime(shownTime);
          needsDisplay = true;
        }
        ImGui::SetItemTooltip("export line %d", e->line);
        ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(kind.c_str()).x);
        ImGui::TextDisabled("%s", kind.c_str());
        ImGui::PopID();
      }
      if (program.exportNames().empty())
        ImGui::TextDisabled(program.running() ? "running..." : "nothing exported: export u");
      // Fields that are not exported: their current values, folded
      const auto hidden = program.debugFields();
      if (!hidden.empty() &&
          ImGui::TreeNodeEx("debug", ImGuiTreeNodeFlags_SpanAvailWidth,
                            "debug (%zu fields not exported)", hidden.size())) {
        for (const auto &name : hidden) {
          const fvm::Export *e = program.find(name);
          ImGui::PushID(name.c_str());
          marker(locationColor(e->location), true);
          std::string kind = e->location ? fvm::locationName(*e->location) : "single";
          if (e->type == fvm::ValueType::Vector)
            kind += " vector";
          if (ImGui::Selectable(name.c_str(), name == program.mainName,
                                ImGuiSelectableFlags_SpanAvailWidth)) {
            program.selectMain(name);
            needsDisplay = true;
          }
          ImGui::SetItemTooltip("current values (not exported)");
          ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(kind.c_str()).x);
          ImGui::TextDisabled("%s", kind.c_str());
          ImGui::PopID();
        }
        ImGui::TreePop();
      }
      ImGui::TreePop();
    }
    ImGui::TreePop();
  }
  ImGui::End();
}

// ------------------------------------------------------------ properties ---

void App::drawLoader() {
  ImGui::RadioButton("Box", &loaderSource, 0);
  ImGui::SameLine();
  ImGui::RadioButton("File", &loaderSource, 1);
  if (loaderSource == 0) {
    ImGui::TextUnformatted("Dimension");
    ImGui::SameLine();
    ImGui::RadioButton("2D", &boxDimension, 2);
    ImGui::SameLine();
    ImGui::RadioButton("3D", &boxDimension, 3);
    if (boxDimension == 2) {
      ImGui::InputInt2("Cells", boxCells);
      for (int d = 0; d < 2; d++)
        boxCells[d] = std::clamp(boxCells[d], 1, 2000);
      ImGui::DragFloat2("Min", boxMin, 0.05f);
      ImGui::DragFloat2("Max", boxMax, 0.05f);
    } else {
      ImGui::InputInt3("Cells", boxCells);
      for (int &c : boxCells)
        c = std::clamp(c, 1, 200);
      ImGui::DragFloat3("Min", boxMin, 0.05f);
      ImGui::DragFloat3("Max", boxMax, 0.05f);
    }
    if (ImGui::Button("Generate"))
      generateBox();
    keyHint("gb");
  } else {
    ImGui::SetNextItemWidth(-60);
    ImGui::InputText("##path", &meshPath);
    ImGui::SameLine();
    if (ImGui::Button("Browse"))
      openPalette(PaletteMode::Files);
    keyHint("<C-o>");
    if (!Flim::isVolumeMeshFile(meshPath))
      ImGui::SliderInt("Voxels", &voxelResolution, 4, 128);
    ImGui::SetItemTooltip("Surface meshes are filled with hexahedra: cells along "
                          "the longest axis (the surface must be closed)");
    if (ImGui::Button("Load"))
      loadMesh(meshPath);
    ImGui::SameLine();
    ImGui::TextDisabled(Flim::isVolumeMeshFile(meshPath) ? "volume mesh (Gmsh, VTK)"
                                                         : "surface (assimp), voxelized");
  }
  if (!loaderError.empty())
    ImGui::TextColored(srgbV(0.8f, 0.15f, 0.15f), "%s", loaderError.c_str());
}

void App::drawProperties() {
  if (!ImGui::Begin(panelTitles[2], &panelOpen[2])) {
    ImGui::End();
    return;
  }
  if (!world) {
    ImGui::SeparatorText("No mesh");
    drawLoader();
    ImGui::End();
    return;
  }
  auto &s = world->view.settings;
  const auto &result = world->view.getResult();
  const bool vector = result && result->type == fvm::ValueType::Vector;
  bool changed = false;
  const ImGuiTreeNodeFlags open = ImGuiTreeNodeFlags_DefaultOpen;

  if (ImGui::CollapsingHeader("Export", open)) {
    if (ImGui::BeginCombo("Display", program.mainName.c_str())) {
      for (auto &name : program.exportNames())
        if (ImGui::Selectable(name.c_str(), name == program.mainName)) {
          program.selectMain(name);
          goToTime(shownTime);
          needsDisplay = true;
        }
      ImGui::EndCombo();
    }
    keyHint("n / p");
    if (const fvm::Export *e = program.mainExport())
      ImGui::TextDisabled("%s %s, %zu frame(s), export line %d",
                          e->location ? fvm::locationName(*e->location) : "single",
                          fvm::valueTypeName(e->type), e->frames.size(), e->line);
    else
      ImGui::TextDisabled("not exported (yet)");
  }

  if (ImGui::CollapsingHeader("Coloring", open)) {
    if (ImGui::Combo("Colormap", &s.colormap, colormapNames, 3))
      changed = true;
    keyHint("m / M");
    colormapPreview(s.colormap, ImVec2(ImGui::CalcItemWidth(), 12));
    if (vector) {
      changed |= ImGui::Combo("Component", &s.component, components, 4);
      keyHint("gv");
    }
    changed |= ImGui::Checkbox("Automatic range", &s.autoRange);
    keyHint("gu");
    ImGui::SameLine();
    ImGui::BeginDisabled(!s.autoRange);
    changed |= ImGui::Checkbox("All frames", &s.rangeOverTime);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("One range over every exported time, so that colors do not "
                          "change meaning through time (g U)");
    if (s.autoRange && s.rangeOverTime && timeRangeNext < frameCount())
      ImGui::TextDisabled("range: scanning frame %zu / %zu", timeRangeNext, frameCount());
    ImGui::SameLine();
    if (ImGui::SmallButton("Rescale")) {
      s.autoRange = true;
      changed = true;
    }
    keyHint("u");
    ImGui::BeginDisabled(s.autoRange);
    const float speed = std::max(1e-6f, (s.rangeMax - s.rangeMin) * 0.005f);
    changed |= ImGui::DragFloatRange2("Range", &s.rangeMin, &s.rangeMax, speed, 0, 0,
                                      "%.4g", "%.4g");
    ImGui::EndDisabled();
  }

  if (ImGui::CollapsingHeader("Styling", open)) {
    int representation = s.showEdges ? 1 : 0;
    const char *representations[] = {"Surface", "Surface With Edges"};
    if (ImGui::Combo("Representation", &representation, representations, 2)) {
      s.showEdges = representation == 1;
      changed = true;
    }
    keyHint("e");
    if (vector) {
      changed |= ImGui::Checkbox("Arrows", &s.showArrows);
      keyHint("ga");
      changed |= ImGui::SliderFloat("Arrow scale", &s.arrowScale, 0.05f, 10.0f, "%.2f",
                                    ImGuiSliderFlags_Logarithmic);
      keyHint("< / >");
    }
    if (result && result->location == fvm::LocationEdge)
      changed |= ImGui::SliderFloat("Edge width", &s.edgeWidth, 0.1f, 5.0f, "%.2f",
                                    ImGuiSliderFlags_Logarithmic);
  }

  if (ImGui::CollapsingHeader("Clip", open)) {
    changed |= ImGui::Checkbox("Clip plane", &s.clip);
    keyHint("c");
    ImGui::BeginDisabled(!s.clip);
    const char *axes[] = {"X", "Y", "Z"};
    if (ImGui::Combo("Normal axis", &s.clipAxis, axes, 3)) {
      s.clipPosition = 0.5f * (world->lo[s.clipAxis] + world->hi[s.clipAxis]);
      changed = true;
    }
    keyHint("gc");
    changed |= ImGui::SliderFloat("Origin", &s.clipPosition, world->lo[s.clipAxis],
                                  world->hi[s.clipAxis]);
    keyHint("[ / ]");
    changed |= ImGui::Checkbox("Invert", &s.clipFlip);
    keyHint("gf");
    ImGui::EndDisabled();
  }

  if (ImGui::CollapsingHeader("Threshold")) {
    const bool cells = result && result->location == fvm::LocationCell;
    ImGui::BeginDisabled(!cells);
    changed |= ImGui::Checkbox("Threshold cells", &s.threshold);
    keyHint("gt");
    const auto &st = world->view.stats();
    const float speed = std::max(1e-6, (st.max - st.min) * 0.005);
    changed |= ImGui::DragFloatRange2("Keep", &s.thresholdMin, &s.thresholdMax, speed);
    ImGui::EndDisabled();
    if (!cells)
      ImGui::TextDisabled("cell results only");
  }

  if (ImGui::CollapsingHeader("Mesh source"))
    drawLoader();

  if (changed)
    redisplay();
  ImGui::End();
}

// ----------------------------------------------------------- information ---

void App::drawInformation() {
  if (!ImGui::Begin(panelTitles[3], &panelOpen[3])) {
    ImGui::End();
    return;
  }
  if (!world) {
    ImGui::TextDisabled("No mesh");
    ImGui::End();
    return;
  }
  const auto &topo = world->mesh.topology;
  const ImGuiTableFlags table = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                ImGuiTableFlags_SizingStretchProp;
  ImGui::SeparatorText(world->name.c_str());
  if (ImGui::BeginTable("##counts", 2, table)) {
    const std::pair<const char *, size_t> rows[] = {{"Cells", topo.numCells()},
                                                    {"Faces", topo.numFaces()},
                                                    {"Edges", topo.numEdges()},
                                                    {"Nodes", topo.numNodes()}};
    for (auto &[name, n] : rows) {
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(name);
      ImGui::TableNextColumn();
      ImGui::Text("%zu", n);
    }
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Bounds");
  if (ImGui::BeginTable("##bounds", 4, table)) {
    ImGui::TableSetupColumn("");
    ImGui::TableSetupColumn("min");
    ImGui::TableSetupColumn("max");
    ImGui::TableSetupColumn("size");
    ImGui::TableHeadersRow();
    for (int d = 0; d < 3; d++) {
      ImGui::TableNextColumn();
      ImGui::Text("%c", "XYZ"[d]);
      ImGui::TableNextColumn();
      ImGui::Text("%.4g", world->lo[d]);
      ImGui::TableNextColumn();
      ImGui::Text("%.4g", world->hi[d]);
      ImGui::TableNextColumn();
      ImGui::Text("%.4g", world->hi[d] - world->lo[d]);
    }
    ImGui::EndTable();
  }

  ImGui::SeparatorText("Data");
  if (ImGui::BeginTable("##data", 4, table)) {
    ImGui::TableSetupColumn("Name");
    ImGui::TableSetupColumn("Kind");
    ImGui::TableSetupColumn("Range / value");
    ImGui::TableSetupColumn("Mean");
    ImGui::TableHeadersRow();
    for (const auto &name : program.exportNames()) {
      const fvm::Export *e = program.find(name);
      if (!e)
        continue;
      ImGui::TableNextColumn();
      if (name == program.mainName)
        ImGui::TextColored(srgbV(0.19f, 0.47f, 0.72f), "%s", name.c_str());
      else
        ImGui::Text("%s", name.c_str());
      ImGui::TableNextColumn();
      ImGui::Text("%s %s", e->location ? fvm::locationName(*e->location) : "single",
                  fvm::valueTypeName(e->type));
      ImGui::TableNextColumn();
      if (auto v = singleValue(*e)) {
        ImGui::TextUnformatted(valueText(*v, e->type).c_str());
        ImGui::TableNextColumn();
      } else if (name == program.mainName && world->view.hasResult()) {
        const auto &st = world->view.stats();
        ImGui::Text("[%.4g, %.4g]", st.min, st.max);
        ImGui::TableNextColumn();
        ImGui::Text("%.4g", st.mean);
      } else {
        ImGui::TextDisabled("%zu frame(s)", e->frames.size());
        ImGui::TableNextColumn();
      }
    }
    ImGui::EndTable();
  }
  ImGui::SeparatorText("Timing");
  ImGui::Text("display %.2f ms   script %.0f ms", program.lastDisplayMs, program.runMs);
  if (program.runtime)
    ImGui::Text("exports: %.1f MB on the device", program.runtime->exportBytes() / 1e6);
  ImGui::Text("Kokkos %s, %d thread(s)", Kokkos::DefaultExecutionSpace::name(),
              Kokkos::DefaultExecutionSpace().concurrency());
  ImGui::End();
}

// ------------------------------------------------------------- functions ---

void App::drawFunctions() {
  if (!ImGui::Begin(panelTitles[4], &panelOpen[4])) {
    ImGui::End();
    return;
  }
  // Script file
  if (ImGui::Button("Open"))
    openPalette(PaletteMode::Scripts);
  keyHint("go");
  ImGui::SameLine();
  if (ImGui::Button("Save")) {
    if (scriptPath.empty())
      openSaveAs();
    else
      saveScript(scriptPath);
  }
  keyHint("gw");
  ImGui::SameLine();
  if (ImGui::Button("Save as"))
    openSaveAs();
  keyHint("gW");
  ImGui::SameLine();
  ImGui::TextDisabled("%s", scriptPath.empty()
                                ? "unsaved script"
                                : fs::path(scriptPath).filename().string().c_str());
  if (!scriptPath.empty())
    ImGui::SetItemTooltip("%s", scriptPath.c_str());

  float reserved = ImGui::GetTextLineHeightWithSpacing() *
                   (1.5f + program.diagnostics.size() +
                    (program.runtimeError() ? 1 : 0));
  if (showSyntax)
    reserved += ImGui::GetContentRegionAvail().y * 0.45f;
  if (focusEditor) {
    ImGui::SetKeyboardFocusHere();
    focusEditor = false;
  }
  ImGui::PushFont(monoFont(), 0.0f);
  if (ImGui::InputTextMultiline(
          "##source", &program.source,
          ImVec2(-1, std::max(80.0f, ImGui::GetContentRegionAvail().y - reserved)),
          ImGuiInputTextFlags_AllowTabInput))
    sourceChanged();
  ImGui::PopFont();
  for (auto &d : program.diagnostics)
    ImGui::TextColored(srgbV(0.8f, 0.15f, 0.15f), "line %d: %s", d.line,
                       d.message.c_str());
  if (auto e = program.runtimeError())
    ImGui::TextColored(srgbV(0.8f, 0.15f, 0.15f), "line %d: %s", e->line, e->message.c_str());
  ImGui::TextDisabled(mode == Mode::Insert ? "-- INSERT --  Esc: back to normal mode"
                                           : "i: edit   Ctrl+Enter: run again");
  ImGui::SameLine();
  ImGui::Checkbox("Syntax", &showSyntax);
  keyHint("g?");
  if (showSyntax) {
    ImGui::BeginChild("##syntax", ImVec2(-1, -1), ImGuiChildFlags_Borders);
    ImGui::PushFont(monoFont(), 0.0f);
    ImGui::TextUnformatted(fvm::builtinHelp());
    ImGui::PopFont();
    ImGui::EndChild();
  }
  ImGui::End();
}

// ------------------------------------------------------------------ time ---

void App::drawTime() {
  if (!ImGui::Begin(panelTitles[5], &panelOpen[5])) {
    ImGui::End();
    return;
  }
  // The run of the script
  ImGui::SeparatorText("Script");
  if (ImGui::Button("Run###run", ImVec2(70, 0)))
    runScript();
  keyHint("<CR>");
  ImGui::SameLine();
  ImGui::BeginDisabled(!program.started() || program.finished());
  const bool resumable = program.paused && program.started();
  if (ImGui::Button(resumable ? "Resume###script" : "Pause###script", ImVec2(70, 0)))
    togglePause();
  ImGui::EndDisabled();
  keyHint(resumable ? "gs" : "<Esc>");
  ImGui::SameLine();
  if (auto e = program.runtimeError())
    ImGui::TextColored(srgbV(0.8f, 0.15f, 0.15f), "error line %d", e->line);
  else if (!program.diagnostics.empty())
    ImGui::TextColored(srgbV(0.8f, 0.15f, 0.15f), "syntax error");
  else if (program.running())
    ImGui::Text("running line %d", program.runtime->currentLine());
  else if (!world)
    ImGui::TextDisabled("no mesh: generate one (g b) or open a file (Ctrl+O)");
  else if (!program.started())
    ImGui::TextDisabled("ready: Run (Enter) starts the script");
  else if (program.paused)
    ImGui::Text("paused at line %d", program.runtime->currentLine());
  else if (program.finished())
    ImGui::TextColored(srgbV(0.2f, 0.55f, 0.25f), "done");
  if (program.runtime) {
    ImGui::TextDisabled("%zu statements, %.0f ms", program.runtime->statementsRun(),
                        program.runMs);
    if (const auto &n = program.runtime->lastSolve())
      ImGui::TextDisabled("last solve %s for %s: %d Newton, %d BiCGSTAB, |r| %.2e -> %.2e",
                          n->residual.c_str(), n->field.c_str(), n->newton, n->linear,
                          n->initialResidual, n->finalResidual);
  }

  // Frames of the displayed export
  ImGui::SeparatorText("Frames");
  const size_t count = frameCount();
  int s = int(step);
  ImGui::SetNextItemWidth(-1);
  char label[96];
  if (program.mainName.empty())
    std::snprintf(label, sizeof label, "nothing exported");
  else if (count == 0)
    std::snprintf(label, sizeof label, "'%s' not exported yet", program.mainName.c_str());
  else
    std::snprintf(label, sizeof label, "t = %.4g (frame %d / %zu)", shownTime, s + 1, count);
  ImGui::BeginDisabled(count < 2);
  if (ImGui::SliderInt("##timeline", &s, 0, int(std::max<size_t>(lastStep(), 1)), label)) {
    playing = false;
    goToStep(size_t(s));
  }
  ImGui::EndDisabled();
  if (ImGui::Button("|<"))
    goToStep(0);
  keyHint("0");
  ImGui::SameLine();
  if (ImGui::Button("<")) {
    playing = false;
    goToStep(step > 0 ? step - 1 : 0);
  }
  keyHint(",");
  ImGui::SameLine();
  if (ImGui::Button(playing ? "Pause###play" : "Play###play", ImVec2(60, 0)))
    playing = !playing;
  keyHint("t");
  ImGui::SameLine();
  if (ImGui::Button(">")) {
    playing = false;
    goToStep(step + 1);
  }
  keyHint(".");
  ImGui::SameLine();
  if (ImGui::Button(">|"))
    goToStep(lastStep());
  keyHint("$");
  ImGui::SameLine();
  ImGui::Checkbox("Loop", &loop);
  keyHint("gl");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-1);
  ImGui::SliderFloat("##rate", &playbackRate, 0.5f, 240.0f, "%.0f frames/s",
                     ImGuiSliderFlags_Logarithmic);

  // print output
  ImGui::SeparatorText("Console");
  ImGui::BeginChild("##console", ImVec2(-1, -1), ImGuiChildFlags_Borders);
  ImGui::PushFont(monoFont(), 0.0f);
  if (program.runtime) {
    const auto &out = program.runtime->output();
    ImGuiListClipper clipper;
    clipper.Begin(int(out.size()));
    while (clipper.Step())
      for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
        ImGui::TextUnformatted(out[i].c_str());
    if (auto e = program.runtimeError())
      ImGui::TextColored(srgbV(0.8f, 0.15f, 0.15f), "line %d: %s", e->line,
                         e->message.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1)
      ImGui::SetScrollHereY(1.0f); // stick to the end
  }
  ImGui::PopFont();
  ImGui::EndChild();
  ImGui::End();
}

// ------------------------------------------------------------------ view ---

void App::drawViewPanel() {
  if (!ImGui::Begin(panelTitles[1], &panelOpen[1])) {
    ImGui::End();
    return;
  }
  auto &cam = scene.camera;
  ImGui::TextUnformatted("Projection");
  ImGui::SameLine();
  if (ImGui::RadioButton("3D", !cam.is2D) && cam.is2D)
    toggle2D();
  ImGui::SameLine();
  if (ImGui::RadioButton("2D", cam.is2D) && !cam.is2D)
    toggle2D();
  keyHint("v");

  ImGui::TextUnformatted("View from");
  static const char *labels[] = {"+X", "+Y", "+Z", "-X", "-Y", "-Z"};
  static const int views[] = {1, 3, 5, 2, 4, 6};
  static const char *keys[] = {"x", "y", "z", "X", "Y", "Z"};
  const float w = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3;
  for (int i = 0; i < 6; i++) {
    if (i % 3)
      ImGui::SameLine();
    const bool active = axisView == views[i];
    if (active)
      ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Header));
    if (ImGui::Button(labels[i], ImVec2(w, 0)))
      viewFromAxis(views[i]);
    if (active)
      ImGui::PopStyleColor();
    keyHint(keys[i]);
  }
  if (ImGui::Button("Reset camera", ImVec2(w * 1.5f, 0)))
    resetCamera();
  keyHint("r");
  ImGui::SameLine();
  if (ImGui::Button("Isometric", ImVec2(-1, 0)))
    isometricView();
  keyHint("gi");

  ImGui::Checkbox("Orientation axes", &showAxes);
  keyHint("o");
  ImGui::SameLine();
  ImGui::Checkbox("Color legend", &showLegend);
  keyHint("b");
  ImGui::SetNextItemWidth(-90);
  const float diagonal = world ? float(world->diagonal) : 2.0f;
  ImGui::SliderFloat("Speed", &cam.speed, diagonal * 0.01f, diagonal * 5, "%.3g",
                     ImGuiSliderFlags_Logarithmic);
  if (cam.is2D) {
    ImGui::SetNextItemWidth(-90);
    ImGui::SliderFloat("Zoom", &cam.orthoScale, cam.minOrthoScale, cam.maxOrthoScale,
                       "%.3g", ImGuiSliderFlags_Logarithmic);
  }
  const Eigen::Vector3f d = cam.viewDirection();
  ImGui::TextDisabled("position (%.3g, %.3g, %.3g)", cam.transform.position.x(),
                      cam.transform.position.y(), cam.transform.position.z());
  ImGui::TextDisabled("direction (%.2f, %.2f, %.2f)", d.x(), d.y(), d.z());
  ImGui::End();
}

// -------------------------------------------------------- view overlays ---

void App::drawViewportOverlay() {
  ImDrawList *dl = ImGui::GetBackgroundDrawList(ImGui::GetMainViewport());
  const ImU32 white = srgb(1, 1, 1), shadow = srgb(0, 0, 0, 0.6f);
  auto text = [&](ImVec2 p, const char *s, ImU32 color) {
    dl->AddText(ImVec2(p.x + 1, p.y + 1), shadow, s);
    dl->AddText(p, color, s);
  };
  if (!world) {
    const char *hint = "No mesh: g b generates a box or a 2D grid, "
                       "Ctrl+O opens a mesh file, go opens a script";
    const ImVec2 ts = ImGui::CalcTextSize(hint);
    dl->AddText(ImVec2(viewPos.x + (viewSize.x - ts.x) / 2, viewPos.y + viewSize.y / 2),
                darkTheme ? srgb(0.8f, 0.8f, 0.8f) : srgb(0.25f, 0.25f, 0.25f), hint);
    return;
  }

  // Single value: in the middle of the view
  const fvm::Export *shown = program.mainExport();
  if (auto value = shown ? singleValue(*shown) : std::nullopt) {
    const std::string s = program.mainName + " = " + valueText(*value, shown->type);
    ImFont *font = ImGui::GetFont();
    const float size = ImGui::GetFontSize() * 1.6f;
    const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, s.c_str());
    const ImVec2 p(viewPos.x + (viewSize.x - ts.x) / 2, viewPos.y + 40);
    dl->AddText(font, size, ImVec2(p.x + 1, p.y + 1), shadow, s.c_str());
    dl->AddText(font, size, p, white, s.c_str());
  }

  // Color legend (ParaView's scalar bar), on the right of the view
  const auto &result = world->view.getResult();
  if (showLegend && result) {
    const auto &s = world->view.settings;
    const float barW = 18, barH = std::min(320.0f, viewSize.y * 0.45f);
    const ImVec2 p0(viewPos.x + viewSize.x - 90, viewPos.y + viewSize.y - barH - 50);
    const int slices = 48;
    for (int i = 0; i < slices; i++) {
      const ImVec4 a = colormap(s.colormap, 1 - i / float(slices));
      const ImVec4 b = colormap(s.colormap, 1 - (i + 1) / float(slices));
      dl->AddRectFilledMultiColor(ImVec2(p0.x, p0.y + barH * i / slices),
                                  ImVec2(p0.x + barW, p0.y + barH * (i + 1) / slices),
                                  srgb(a.x, a.y, a.z), srgb(a.x, a.y, a.z),
                                  srgb(b.x, b.y, b.z), srgb(b.x, b.y, b.z));
    }
    dl->AddRect(p0, ImVec2(p0.x + barW, p0.y + barH), white);
    for (int k = 0; k <= 4; k++) {
      const float y = p0.y + barH * k / 4;
      const double v = s.rangeMax + (s.rangeMin - s.rangeMax) * k / 4.0;
      char buf[32];
      std::snprintf(buf, sizeof buf, "%.3g", v);
      dl->AddLine(ImVec2(p0.x + barW, y), ImVec2(p0.x + barW + 4, y), white);
      text(ImVec2(p0.x + barW + 7, y - ImGui::GetFontSize() / 2), buf, white);
    }
    std::string title = program.mainName;
    if (result->type == fvm::ValueType::Vector)
      title += std::string(" ") + components[s.component];
    const float tw = ImGui::CalcTextSize(title.c_str()).x;
    text(ImVec2(std::min(p0.x, viewPos.x + viewSize.x - tw - 8),
                p0.y - ImGui::GetFontSize() - 8),
         title.c_str(), white);
  }

  // Orientation axes, bottom left (X red, Y yellow, Z green as in ParaView)
  if (showAxes) {
    const auto &cam = scene.camera;
    const float k = float(M_PI) / 360.0f; // camera angles are half degrees
    const Eigen::Matrix3f view =
        (Eigen::AngleAxisf(-cam.pitch * k, Eigen::Vector3f::UnitX()) *
         Eigen::AngleAxisf(-cam.yaw * k, Eigen::Vector3f::UnitY()))
            .toRotationMatrix();
    const ImVec2 c(viewPos.x + 55, viewPos.y + viewSize.y - 55);
    const float len = 36;
    struct Axis {
      Eigen::Vector3f v;
      ImU32 color;
      const char *name;
    } axes[3] = {{view * Eigen::Vector3f::UnitX(), srgb(0.9f, 0.2f, 0.2f), "X"},
                 {view * Eigen::Vector3f::UnitY(), srgb(0.95f, 0.85f, 0.2f), "Y"},
                 {view * Eigen::Vector3f::UnitZ(), srgb(0.3f, 0.8f, 0.3f), "Z"}};
    std::sort(std::begin(axes), std::end(axes),
              [](const Axis &a, const Axis &b) { return a.v.z() < b.v.z(); });
    for (auto &a : axes) {
      const ImVec2 e(c.x + a.v.x() * len, c.y - a.v.y() * len);
      dl->AddLine(c, e, shadow, 4);
      dl->AddLine(c, e, a.color, 2.5f);
      text(ImVec2(e.x + (a.v.x() >= 0 ? 3 : -11), e.y - 8), a.name, a.color);
    }
  }

  // Camera mode, top left of the view
  {
    char buf[64];
    text(ImVec2(viewPos.x + 10, viewPos.y + 8), scene.camera.is2D ? "2D" : "3D",
         white);
    if (program.running()) {
      std::snprintf(buf, sizeof buf, "running line %d", program.runtime->currentLine());
      text(ImVec2(viewPos.x + 40, viewPos.y + 8), buf, srgb(1, 0.85f, 0.4f));
    } else if (auto e = program.runtimeError()) {
      std::snprintf(buf, sizeof buf, "error line %d", e->line);
      text(ImVec2(viewPos.x + 40, viewPos.y + 8), buf, srgb(1, 0.4f, 0.35f));
    }
  }
}

} // namespace fields
