// Actions, vim like key sequences, command palette and keyboard help.
#include "app.hh"
#include "api/fvm/mesh_loader.hh"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>
#include <sstream>

namespace fields {

// XKB options of the session (XKB_DEFAULT_OPTIONS, or Hyprland's
// input:kb_options) mapping Caps Lock to Escape
bool capsRemappedToEscape() {
  std::string options;
  if (const char *env = std::getenv("XKB_DEFAULT_OPTIONS"))
    options = env;
  if (std::getenv("HYPRLAND_INSTANCE_SIGNATURE"))
    if (FILE *p = popen("hyprctl getoption input:kb_options 2>/dev/null", "r")) {
      char buf[512];
      while (std::fgets(buf, sizeof buf, p))
        options += buf;
      pclose(p);
    }
  return options.find("caps:escape") != std::string::npos ||
         options.find("caps:swapescape") != std::string::npos;
}

bool App::escapePressed() const {
  return ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
         (capsAsEscape && ImGui::IsKeyPressed(ImGuiKey_CapsLock, false));
}

namespace {

bool parseNumbers(const std::string &text, std::vector<double> &out) {
  std::istringstream in(text);
  out.clear();
  double v;
  while (in >> v)
    out.push_back(v);
  return in.eof() && !out.empty();
}

// Subsequence match, higher is better; -1: no match
int fuzzyScore(const std::string &text, const std::string &pattern) {
  if (pattern.empty())
    return 0;
  int score = 0, last = -2;
  size_t p = 0;
  for (size_t i = 0; i < text.size() && p < pattern.size(); i++) {
    if (std::tolower((unsigned char)text[i]) ==
        std::tolower((unsigned char)pattern[p])) {
      score += (int(i) == last + 1) ? 6 : 1; // consecutive matches
      if (i == 0 || text[i - 1] == ' ' || text[i - 1] == ':')
        score += 4; // word starts
      last = int(i);
      p++;
    }
  }
  return p == pattern.size() ? score : -1;
}

} // namespace

std::string formatKeys(const std::string &keys) {
  if (keys.empty())
    return "";
  if (keys[0] == '<' && keys.size() > 2 && keys.back() == '>') {
    std::string res = keys.substr(1, keys.size() - 2);
    if (res.rfind("C-", 0) == 0) {
      std::string k = res.substr(2);
      if (k.size() == 1)
        k[0] = std::toupper(k[0]);
      return "Ctrl+" + k;
    }
    if (res == "CR")
      return "Enter";
    return res;
  }
  std::string res;
  for (char c : keys) {
    if (!res.empty())
      res += ' ';
    res += c;
  }
  return res;
}

// ---------------------------------------------------------------- actions --

void App::registerActions() {
  // Settings of the current world (it changes when a mesh is loaded)
  auto S = [this]() -> Flim::FieldDisplaySettings & { return settings(); };
  auto add = [this](std::string cat, std::string label, std::string keys,
                    std::function<void()> run,
                    std::function<bool()> checked = nullptr) -> Action & {
    actions.push_back(makeAction(std::move(cat), std::move(label), std::move(keys),
                                 std::move(run), std::move(checked)));
    return actions.back();
  };
  auto addPrompt = [this](std::string cat, std::string label, std::string keys,
                          std::string prompt, std::function<std::string()> def,
                          std::function<void(const std::string &)> runWith) {
    Action a;
    a.category = std::move(cat);
    a.label = std::move(label);
    a.keys = std::move(keys);
    a.prompt = std::move(prompt);
    a.defaultValue = std::move(def);
    a.runWith = std::move(runWith);
    actions.push_back(std::move(a));
  };
  auto number = [](double v) {
    std::ostringstream s;
    s << v;
    return s.str();
  };

  // General
  add("General", "Command palette", "<C-Space>", [this] { openPalette(); });
  add("General", "Command palette", ":", [this] { openPalette(); });
  add("General", "Keyboard shortcuts", "?", [this] { showHelp = !showHelp; },
      [this] { return showHelp; });
  add("General", "Dark theme", "gd", [this] { setDarkTheme(!darkTheme); },
      [this] { return darkTheme; });
  add("General", "Caps Lock acts as Escape", "", [this] {
    capsAsEscape = !capsAsEscape;
    notify(capsAsEscape ? "Caps Lock = Escape" : "Caps Lock = Caps Lock");
  }, [this] { return capsAsEscape; });
  add("General", "Quit", "", [this] {
    glfwSetWindowShouldClose(api.getWindow(), GLFW_TRUE);
  });

  // Scripts
  add("File", "Open script...", "go", [this] { openPalette(PaletteMode::Scripts); });
  add("File", "Save script", "gw", [this] {
    if (scriptPath.empty())
      openSaveAs();
    else
      saveScript(scriptPath);
  });
  addPrompt("File", "Save script as...", "gW", "file", [this] {
    return scriptPath.empty() ? (scriptsFolder() / "script.flim").string() : scriptPath;
  }, [this](const std::string &path) { saveScript(path); });

  // File / mesh
  add("File", "Open mesh file...", "<C-o>",
      [this] { openPalette(PaletteMode::Files); });
  add("File", "Reload mesh file", "gR", [this] {
    if (meshPath.empty())
      notify("no mesh file loaded");
    else
      loadMesh(meshPath);
  });
  addPrompt("File", "Generate box...", "gb",
            "3D: nx ny nz [xmin ymin zmin xmax ymax zmax], 2D: nx ny [xmin ymin xmax ymax]",
            [this] {
              std::string s;
              for (int d = 0; d < (boxDimension == 2 ? 2 : 3); d++)
                s += (d ? " " : "") + std::to_string(boxCells[d]);
              return s;
            },
            [this](const std::string &text) {
              std::vector<double> n;
              if (!parseNumbers(text, n) ||
                  (n.size() != 2 && n.size() != 3 && n.size() != 6 && n.size() != 9)) {
                notify("expected 2 or 6 numbers (2D grid), 3 or 9 (3D box)");
                return;
              }
              const int dim = n.size() == 2 || n.size() == 6 ? 2 : 3;
              boxDimension = dim;
              for (int d = 0; d < dim; d++)
                boxCells[d] = std::clamp(int(n[d]), 1, dim == 2 ? 2000 : 200);
              if (n.size() > 3)
                for (int d = 0; d < dim; d++) {
                  boxMin[d] = n[dim + d];
                  boxMax[d] = n[2 * dim + d];
                }
              generateBox();
            });
  add("File", "Generate 2D grid (as the box, in the xy plane)", "", [this] {
    boxDimension = 2;
    generateBox();
  });
  addPrompt("File", "Voxel resolution...", "", "cells along the longest axis",
            [this] { return std::to_string(voxelResolution); },
            [this](const std::string &text) {
              voxelResolution = std::clamp(std::atoi(text.c_str()), 4, 256);
            });

  // View
  static const char *axisNames[] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
  static const char *axisKeys[] = {"x", "X", "y", "Y", "z", "Z"};
  for (int i = 0; i < 6; i++)
    add("View", std::string("View from ") + axisNames[i], axisKeys[i], [this, i] {
      // x twice: the opposite side
      const int view = i + 1;
      viewFromAxis(view % 2 == 1 && axisView == view ? view + 1 : view);
    });
  add("View", "2D view (parallel projection)", "v", [this] { toggle2D(); },
      [this] { return scene.camera.is2D; });
  add("View", "Reset camera", "r", [this] { resetCamera(); });
  add("View", "Isometric view", "gi", [this] { isometricView(); });
  add("View", "Orientation axes", "o", [this] { showAxes = !showAxes; },
      [this] { return showAxes; });
  add("View", "Color legend", "b", [this] { showLegend = !showLegend; },
      [this] { return showLegend; });
  add("View", "Show panels", "\\", [this] { showPanels = !showPanels; },
      [this] { return showPanels; });
  add("View", "Reset layout", "g0", [this] { resetLayout = true; });
  static const char *panelNames[] = {"Pipeline Browser", "View", "Properties",
                                     "Information", "Script", "Time"};
  for (int i = 0; i < 6; i++)
    add("View", std::string("Panel: ") + panelNames[i], "g" + std::to_string(i + 1),
        [this, i] {
          panelOpen[i] = !panelOpen[i];
          showPanels = true;
          if (panelOpen[i])
            ImGui::SetWindowFocus(panelNames[i]);
        },
        [this, i] { return panelOpen[i]; });
  addPrompt("View", "Camera speed...", "", "units per second",
            [this, number] { return number(scene.camera.speed); },
            [this](const std::string &text) {
              scene.camera.speed = std::max(1e-6, std::atof(text.c_str()));
            });

  // Display
  add("Display", "Cell edges (Surface With Edges)", "e",
      [this, S] { S().showEdges = !S().showEdges; redisplay(); },
      [S] { return S().showEdges; });
  add("Display", "Next colormap", "m",
      [this, S] { S().colormap = (S().colormap + 1) % 3; redisplay(); });
  add("Display", "Previous colormap", "M",
      [this, S] { S().colormap = (S().colormap + 2) % 3; redisplay(); });
  add("Display", "Rescale to data range", "u",
      [this, S] { S().autoRange = true; redisplay(); });
  add("Display", "Automatic range", "gu",
      [this, S] { S().autoRange = !S().autoRange; redisplay(); },
      [S] { return S().autoRange; });
  add("Display", "Range over all time steps", "gU",
      [this, S] {
        S().rangeOverTime = !S().rangeOverTime;
        S().autoRange = true;
        redisplay();
        notify(S().rangeOverTime ? "color range: all time steps" : "color range: current step");
      },
      [S] { return S().rangeOverTime; });
  addPrompt("Display", "Set range...", "", "min max",
            [this, S, number] { return number(S().rangeMin) + " " + number(S().rangeMax); },
            [this, S](const std::string &text) {
              std::vector<double> n;
              if (!parseNumbers(text, n) || n.size() != 2) {
                notify("expected: min max");
                return;
              }
              S().autoRange = false;
              S().rangeMin = n[0];
              S().rangeMax = n[1];
              redisplay();
            });
  add("Display", "Next vector component", "gv",
      [this, S] { S().component = (S().component + 1) % 4; redisplay(); });
  add("Display", "Arrows (vector results)", "ga",
      [this, S] { S().showArrows = !S().showArrows; redisplay(); },
      [S] { return S().showArrows; });
  add("Display", "Larger arrows", ">",
      [this, S] { S().arrowScale *= 1.25f; redisplay(); });
  add("Display", "Smaller arrows", "<",
      [this, S] { S().arrowScale /= 1.25f; redisplay(); });
  addPrompt("Display", "Edge tube width...", "", "relative width",
            [S, number] { return number(S().edgeWidth); },
            [this, S](const std::string &text) {
              S().edgeWidth = std::max(0.01, std::atof(text.c_str()));
              redisplay();
            });

  // Clip / threshold
  add("Filters", "Clip plane", "c", [this, S] { S().clip = !S().clip; redisplay(); },
      [S] { return S().clip; });
  auto moveClip = [this, S](double fraction) {
    auto &s = S();
    const int a = s.clipAxis;
    if (!world)
      return;
    s.clip = true;
    s.clipPosition = std::clamp(
        s.clipPosition + fraction * (world->hi[a] - world->lo[a]), world->lo[a],
        world->hi[a]);
    redisplay();
  };
  add("Filters", "Move clip plane forward", "]", [moveClip] { moveClip(0.02); });
  add("Filters", "Move clip plane backward", "[", [moveClip] { moveClip(-0.02); });
  add("Filters", "Move clip plane forward (x10)", "}", [moveClip] { moveClip(0.2); });
  add("Filters", "Move clip plane backward (x10)", "{", [moveClip] { moveClip(-0.2); });
  add("Filters", "Next clip axis", "gc", [this, S] {
    auto &s = S();
    s.clipAxis = (s.clipAxis + 1) % 3;
    if (world)
      s.clipPosition = 0.5 * (world->lo[s.clipAxis] + world->hi[s.clipAxis]);
    s.clip = true;
    redisplay();
    notify(std::string("clip along ") + "xyz"[s.clipAxis]);
  });
  add("Filters", "Flip clip side", "gf",
      [this, S] { S().clipFlip = !S().clipFlip; redisplay(); },
      [S] { return S().clipFlip; });
  addPrompt("Filters", "Clip position...", "", "position along the clip axis",
            [S, number] { return number(S().clipPosition); },
            [this, S](const std::string &text) {
              S().clip = true;
              S().clipPosition = std::atof(text.c_str());
              redisplay();
            });
  add("Filters", "Threshold (cell results)", "gt",
      [this, S] { S().threshold = !S().threshold; redisplay(); },
      [S] { return S().threshold; });
  addPrompt("Filters", "Threshold range...", "", "min max",
            [this, S, number] { return number(S().thresholdMin) + " " + number(S().thresholdMax); },
            [this, S](const std::string &text) {
              std::vector<double> n;
              if (!parseNumbers(text, n) || n.size() != 2) {
                notify("expected: min max");
                return;
              }
              S().threshold = true;
              S().thresholdMin = n[0];
              S().thresholdMax = n[1];
              redisplay();
            });

  // Functions
  add("Script", "Next export", "n", [this] { selectFunction(1); });
  add("Script", "Previous export", "p", [this] { selectFunction(-1); });
  add("Script", "Edit the script (insert mode)", "i", [this] {
    panelOpen[4] = true;
    showPanels = true;
    focusEditor = true;
  });
  add("Script", "Syntax help", "g?", [this] { showSyntax = !showSyntax; },
      [this] { return showSyntax; });
  add("Script", "Run the script again", "<CR>", [this] { runScript(); });
  add("Script", "Pause / resume the script", "gs", [this] { togglePause(); },
      [this] { return program.paused; });

  // Time
  add("Time", "Play / pause", "t", [this] {
    playing = !playing;
    if (playing && step >= lastStep() && !loop)
      goToStep(0);
  }, [this] { return playing; });
  add("Time", "First frame", "0", [this] { goToStep(0); });
  add("Time", "Last frame", "$", [this] { goToStep(lastStep()); });
  add("Time", "Next frame", ".", [this] { playing = false; goToStep(step + 1); });
  add("Time", "Previous frame", ",",
      [this] { playing = false; goToStep(step > 0 ? step - 1 : 0); });
  add("Time", "Faster playback", "+", [this] { playbackRate = std::min(playbackRate * 1.5f, 1000.0f); });
  add("Time", "Slower playback", "-", [this] { playbackRate = std::max(playbackRate / 1.5f, 0.5f); });
  add("Time", "Loop playback", "gl", [this] { loop = !loop; }, [this] { return loop; });
  addPrompt("Time", "Go to time...", "", "time", [this, number] { return number(shownTime); },
            [this](const std::string &text) {
              playing = false;
              goToTime(std::atof(text.c_str()));
              goToStep(step);
            });
  addPrompt("Time", "Playback speed...", "", "steps per second",
            [this, number] { return number(playbackRate); },
            [this](const std::string &text) {
              playbackRate = std::clamp(float(std::atof(text.c_str())), 0.1f, 1000.0f);
            });
}

std::vector<Action> App::dynamicActions() {
  std::vector<Action> res;
  for (auto &name : program.exportNames())
    res.push_back(makeAction("Export", name, "", [this, name] {
                     program.selectMain(name);
                     goToTime(shownTime);
                     needsDisplay = true;
                   },
                   [this, name] { return program.mainName == name; }));
  for (int i = 0; i < 3; i++)
    res.push_back(makeAction("Colormap", colormapNames[i], "", [this, i] {
                     settings().colormap = i;
                     redisplay();
                   },
                   [this, i] { return settings().colormap == i; }));
  static const char *components[] = {"Magnitude", "X", "Y", "Z"};
  for (int i = 0; i < 4; i++)
    res.push_back(makeAction("Component", components[i], "", [this, i] {
                     settings().component = i;
                     redisplay();
                   },
                   [this, i] { return settings().component == i; }));
  return res;
}

void App::execute(const Action &action) {
  if (action.enabled && !action.enabled()) {
    notify(action.label + " is not available");
    return;
  }
  if (!action.prompt.empty()) {
    promptStorage = action;
    promptAction = &promptStorage;
    promptValue = action.defaultValue ? action.defaultValue() : "";
    openPalette(PaletteMode::Prompt);
    return;
  }
  if (action.run)
    action.run();
}

// -------------------------------------------------------------- keyboard --

void App::handleKeys() {
  ImGuiIO &io = ImGui::GetIO();
  const double now = ImGui::GetTime();
  auto chord = [](ImGuiKeyChord c) { return ImGui::IsKeyChordPressed(c); };
  auto runKeys = [this](const std::string &keys) {
    for (auto &a : actions)
      if (a.keys == keys) {
        execute(a);
        return true;
      }
    return false;
  };

  // Anywhere
  if (chord(ImGuiMod_Ctrl | ImGuiKey_Space)) {
    if (paletteOpen)
      closePalette();
    else {
      ImGui::ClearActiveID(); // keep what was typed in the editor
      openPalette();
    }
    return;
  }

  if (mode == Mode::Palette)
    return; // drawPalette handles its keys

  if (mode == Mode::Insert) {
    if (escapePressed()) {
      // Leave insert mode: deactivate the text field before it sees the
      // escape key (which would revert the whole edit)
      ImGui::ClearActiveID();
      ImGui::SetWindowFocus(nullptr);
      notify("-- NORMAL --");
    }
    if (chord(ImGuiMod_Ctrl | ImGuiKey_Enter))
      runScript();
    return;
  }

  // NORMAL mode
  if (escapePressed()) {
    pending.clear();
    showHelp = false;
    if (program.running()) {
      program.paused = true;
      notify("script paused (gs resumes, Enter runs it again)");
    }
    ImGui::SetWindowFocus(nullptr);
  }
  if (chord(ImGuiMod_Ctrl | ImGuiKey_O))
    runKeys("<C-o>");
  if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
      ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
    runKeys("<CR>");
  if (ImGui::IsKeyPressed(ImGuiKey_F1, false))
    showHelp = !showHelp;

  if (!pending.empty() && now - pendingTime > 1.5)
    pending.clear();

  if (io.KeyCtrl || io.KeyAlt || io.KeySuper)
    return;
  for (ImWchar wc : io.InputQueueCharacters) {
    if (wc >= 128)
      continue;
    const char c = static_cast<char>(wc);
    // Camera keys move the camera, except inside a key sequence
    if (pending.empty() && std::string("wasdhjkl ").find(c) != std::string::npos)
      continue;
    std::string keys = pending + c;
    bool prefix = false, done = false;
    for (auto &a : actions) {
      if (a.keys == keys) {
        pending.clear();
        execute(a);
        done = true;
        break;
      }
      if (a.keys.size() > keys.size() && a.keys.compare(0, keys.size(), keys) == 0)
        prefix = true;
    }
    if (done)
      continue;
    if (prefix) {
      pending = keys;
      pendingTime = now;
    } else {
      if (!pending.empty())
        notify("no mapping for " + formatKeys(keys));
      pending.clear();
    }
  }
  // Do not move the camera while a sequence such as "ga" is being typed
  if (!pending.empty())
    scene.camera.controls = false;
}

// The demo scripts: res/ of the source tree (the app runs from build/)
fs::path scriptsFolder() {
  std::error_code ec;
  for (fs::path dir = fs::current_path(); !dir.empty(); dir = dir.parent_path()) {
    if (fs::is_directory(dir / "res", ec))
      return dir / "res";
    if (dir == dir.parent_path())
      break;
  }
  return fs::current_path();
}

void App::openSaveAs() {
  for (auto &a : actions)
    if (a.label == "Save script as...")
      return execute(a);
}

// --------------------------------------------------------------- palette --

void App::openPalette(PaletteMode m) {
  paletteOpen = true;
  paletteFocus = true;
  paletteMode = m;
  paletteFilter.clear();
  paletteSelection = 0;
  if (m == PaletteMode::Files)
    paletteDir = meshPath.empty() ? browseDir : fs::path(meshPath).parent_path();
  if (m == PaletteMode::Scripts)
    paletteDir = !scriptDir.empty() ? scriptDir : scriptsFolder();
  pending.clear();
}

void App::closePalette() {
  paletteOpen = false;
  promptAction = nullptr;
  ImGui::ClearActiveID();
  ImGui::SetWindowFocus(nullptr);
}

void App::drawPalette() {
  if (!paletteOpen)
    return;
  const ImGuiViewport *vp = ImGui::GetMainViewport();
  const float width = std::min(640.0f, vp->WorkSize.x - 40);
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + (vp->WorkSize.x - width) / 2,
                                 vp->WorkPos.y + vp->WorkSize.y * 0.08f));
  ImGui::SetNextWindowSize(ImVec2(width, 0));
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4);
  ImGui::Begin("##palette", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_AlwaysAutoResize);
  ImGui::PopStyleVar(2);

  const bool escape = escapePressed();
  auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };
  auto chord = [](ImGuiKeyChord c) { return ImGui::IsKeyChordPressed(c, ImGuiInputFlags_Repeat); };
  const bool down = pressed(ImGuiKey_DownArrow) || chord(ImGuiMod_Ctrl | ImGuiKey_N) ||
                    chord(ImGuiMod_Ctrl | ImGuiKey_J) ||
                    (pressed(ImGuiKey_Tab) && !ImGui::GetIO().KeyShift);
  const bool up = pressed(ImGuiKey_UpArrow) || chord(ImGuiMod_Ctrl | ImGuiKey_P) ||
                  chord(ImGuiMod_Ctrl | ImGuiKey_K) ||
                  (pressed(ImGuiKey_Tab) && ImGui::GetIO().KeyShift);

  // ---- prompt: one value for an action
  if (paletteMode == PaletteMode::Prompt && promptAction) {
    ImGui::TextDisabled("%s: %s", promptAction->category.c_str(),
                        promptAction->label.c_str());
    ImGui::TextUnformatted(promptAction->prompt.c_str());
    if (paletteFocus) {
      ImGui::SetKeyboardFocusHere();
      paletteFocus = false;
    }
    ImGui::SetNextItemWidth(-1);
    const bool enter = ImGui::InputText("##prompt", &promptValue,
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::TextDisabled("Enter: apply   Esc: cancel");
    ImGui::End();
    if (enter) {
      Action a = *promptAction;
      std::string value = promptValue;
      closePalette();
      a.runWith(value);
    } else if (escape)
      closePalette();
    return;
  }

  // ---- list of commands or files
  struct Entry {
    std::string category, label, keys;
    bool checked = false;
    std::function<void()> run;
    int score = 0;
  };
  std::vector<Entry> entries;
  if (paletteMode == PaletteMode::Commands) {
    ImGui::TextDisabled("Commands  (Ctrl+Space or :)");
    auto addAction = [&](const Action &a) {
      const std::string text = a.category + ": " + a.label;
      const int score = fuzzyScore(text, paletteFilter);
      if (score < 0)
        return;
      for (auto &e : entries) // ":" and Ctrl+Space both open the palette
        if (e.category == a.category && e.label == a.label)
          return;
      entries.push_back({a.category, a.label,
                         formatKeys(a.keys), a.checked && a.checked(),
                         [this, a] { execute(a); }, score});
    };
    for (auto &a : actions)
      addAction(a);
    for (auto &a : dynamicActions())
      addAction(a);
    if (!paletteFilter.empty())
      std::stable_sort(entries.begin(), entries.end(),
                       [](const Entry &a, const Entry &b) { return a.score > b.score; });
  } else {
    const bool scripts = paletteMode == PaletteMode::Scripts;
    ImGui::TextDisabled(scripts ? "Open script (.flim): %s" : "Open mesh file: %s",
                        paletteDir.string().c_str());
    std::vector<fs::directory_entry> items;
    std::error_code ec;
    for (auto &e : fs::directory_iterator(
             paletteDir, fs::directory_options::skip_permission_denied, ec)) {
      if (e.is_directory(ec)) {
        if (e.path().filename().string()[0] != '.')
          items.push_back(e);
        continue;
      }
      std::string ext = e.path().extension().string();
      std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
      const auto &exts = Flim::loadableExtensions();
      if (scripts ? ext == ".flim" || ext == ".txt"
                  : std::find(exts.begin(), exts.end(), ext) != exts.end())
        items.push_back(e);
    }
    std::sort(items.begin(), items.end(), [](auto &a, auto &b) {
      if (a.is_directory() != b.is_directory())
        return a.is_directory();
      return a.path().filename() < b.path().filename();
    });
    entries.push_back({"", "../", "", false, [this] {
                         paletteDir = paletteDir.parent_path();
                         paletteFilter.clear();
                         paletteSelection = 0;
                         paletteFocus = true;
                       }});
    for (auto &e : items) {
      const bool dir = e.is_directory();
      const std::string name = e.path().filename().string() + (dir ? "/" : "");
      const int score = fuzzyScore(name, paletteFilter);
      if (score < 0)
        continue;
      fs::path path = e.path();
      std::string kind = dir || scripts ? ""
                         : Flim::isVolumeMeshFile(path.string()) ? "volume"
                                                                 : "surface";
      entries.push_back({kind, name, "", false,
                         [this, path, dir, scripts] {
                           if (dir) {
                             paletteDir = path;
                             paletteFilter.clear();
                             paletteSelection = 0;
                             paletteFocus = true;
                           } else if (scripts) {
                             closePalette();
                             openScript(path.string());
                           } else {
                             browseDir = path.parent_path();
                             closePalette();
                             loadMesh(path.string());
                           }
                         },
                         score});
    }
    if (!paletteFilter.empty())
      std::stable_sort(entries.begin() + 1, entries.end(),
                       [](const Entry &a, const Entry &b) { return a.score > b.score; });
  }

  if (paletteFocus) {
    ImGui::SetKeyboardFocusHere();
    paletteFocus = false;
  }
  ImGui::SetNextItemWidth(-1);
  const std::string before = paletteFilter;
  const bool enter = ImGui::InputTextWithHint("##filter", "type to search",
                                              &paletteFilter,
                                              ImGuiInputTextFlags_EnterReturnsTrue);
  if (paletteFilter != before) // first match (after "../" for files)
    paletteSelection =
        (paletteMode == PaletteMode::Files || paletteMode == PaletteMode::Scripts) && !paletteFilter.empty() && entries.size() > 1;
  // Backspace on an empty filter: parent directory
  if ((paletteMode == PaletteMode::Files || paletteMode == PaletteMode::Scripts) && before.empty() &&
      ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
    paletteDir = paletteDir.parent_path();
    paletteSelection = 0;
  }

  const int n = int(entries.size());
  if (down && n > 0)
    paletteSelection = (paletteSelection + 1) % n;
  if (up && n > 0)
    paletteSelection = (paletteSelection + n - 1) % n;
  paletteSelection = std::clamp(paletteSelection, 0, std::max(0, n - 1));

  std::function<void()> chosen;
  const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
  ImGui::BeginChild("##entries", ImVec2(-1, rowHeight * std::min(n, 14) + 6),
                    ImGuiChildFlags_None);
  if (ImGui::BeginTable("##entries_table", 3, ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("category", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("keys", ImGuiTableColumnFlags_WidthFixed);
    for (int i = 0; i < n; i++) {
      const Entry &e = entries[i];
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::PushID(i);
      std::string label = (e.checked ? "[x] " : "") + e.label;
      if (paletteMode == PaletteMode::Commands)
        label = e.category + ": " + label;
      if (ImGui::Selectable(label.c_str(), i == paletteSelection,
                            ImGuiSelectableFlags_SpanAllColumns))
        chosen = e.run;
      if (i == paletteSelection && (up || down))
        ImGui::SetScrollHereY();
      ImGui::PopID();
      ImGui::TableNextColumn();
      if ((paletteMode == PaletteMode::Files || paletteMode == PaletteMode::Scripts))
        ImGui::TextDisabled("%s", e.category.c_str());
      ImGui::TableNextColumn();
      ImGui::TextDisabled("%s", e.keys.c_str());
    }
    ImGui::EndTable();
  }
  ImGui::EndChild();
  ImGui::TextDisabled((paletteMode == PaletteMode::Files || paletteMode == PaletteMode::Scripts)
                          ? "Enter: open   Backspace: parent   Ctrl+J/K, Up/Down: move   Esc: close"
                          : "Enter: run   Ctrl+J/K, Ctrl+N/P, Up/Down: move   Esc: close");
  ImGui::End();

  if (enter && n > 0)
    chosen = entries[paletteSelection].run;
  if (chosen) {
    if (paletteMode == PaletteMode::Commands)
      closePalette();
    chosen();
  } else if (escape)
    closePalette();
}

// ------------------------------------------------------------------ help --

void App::drawHelp() {
  if (!showHelp)
    return;
  const ImGuiViewport *vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x / 2,
                                 vp->WorkPos.y + vp->WorkSize.y / 2),
                          ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(760, vp->WorkSize.y * 0.8f), ImGuiCond_Appearing);
  if (!ImGui::Begin("Keyboard shortcuts", &showHelp,
                    ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::End();
    return;
  }
  ImGui::TextWrapped(
      "NORMAL mode: keys run actions (sequences such as \"g c\" too). Typing in a "
      "text field is INSERT mode, Esc goes back to NORMAL. Every action is in the "
      "command palette (Ctrl+Space or :).");
  ImGui::Separator();
  auto table = [](const char *id) {
    return ImGui::BeginTable(id, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                        ImGuiTableFlags_SizingFixedFit);
  };
  if (ImGui::BeginTable("##help_columns", 2)) {
    ImGui::TableNextColumn();
    ImGui::SeparatorText("Camera");
    if (table("##camera")) {
      const char *rows[][2] = {{"w a s d", "move (2D: pan)"},
                               {"space / shift", "up / down (2D: zoom)"},
                               {"h j k l", "look around (2D: pan)"}};
      for (auto &r : rows) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r[0]);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r[1]);
      }
      ImGui::EndTable();
    }
    std::string category;
    int column = 0;
    bool open = false;
    for (size_t i = 0; i < actions.size(); i++) {
      const Action &a = actions[i];
      if (a.keys.empty())
        continue;
      if (a.category != category) {
        if (open)
          ImGui::EndTable();
        category = a.category;
        if (category == "Display" && column == 0) {
          ImGui::TableNextColumn();
          column = 1;
        }
        ImGui::SeparatorText(category.c_str());
        open = table(category.c_str());
      }
      if (!open)
        continue;
      ImGui::TableNextColumn();
      ImGui::PushFont(monoFont(), 0.0f);
      ImGui::TextUnformatted(formatKeys(a.keys).c_str());
      ImGui::PopFont();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(a.label.c_str());
    }
    if (open)
      ImGui::EndTable();
    ImGui::EndTable();
  }
  ImGui::End();
}

} // namespace fields
