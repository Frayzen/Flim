// Interactive mesh scripts: load or generate a mesh, write a script of
// fields, matrices and solves in the editor, visualize what it exports.
//
// Usage (from the build directory):
//   ./simulations/fields/fields [cells per axis | mesh file] [script.flim]
#include "api/fvm/mesh_loader.hh"
#include "app.hh"
#include <Kokkos_Core.hpp>
#include <cstdio>
#include <imgui_internal.h>
#include <cstdlib>
#include <iostream>
#include <sstream>

namespace fields {

const char *defaultSource = R"(// Open a script with go (res/heat.flim is a demo), save it with gw.
// Run it with Enter; g? shows the syntax.
)";

} // namespace fields

int main(int argc, char *argv[]) {
  Kokkos::ScopeGuard kokkos(argc, argv);
  Flim::FlimAPI api = Flim::FlimAPI::init();

  // No mesh unless given: a file, or a grid: "20" (20^3 box), "64x64" (2D
  // grid), "40x20x10" (box), always in [-1, 1]^d. A .flim file is a script.
  std::optional<fvm::Mesh> mesh;
  std::string name, meshArg, scriptArg;
  for (int i = 1; i < argc; i++) {
    const std::string arg = argv[i];
    if (fields::fs::path(arg).extension() == ".flim")
      scriptArg = arg;
    else
      meshArg = arg;
  }
  std::vector<size_t> cells;
  {
    std::istringstream in(meshArg);
    std::string token;
    while (std::getline(in, token, 'x')) {
      const size_t c = std::strtoul(token.c_str(), nullptr, 10);
      if (c == 0 || token.find_first_not_of("0123456789") != std::string::npos) {
        cells.clear();
        break;
      }
      cells.push_back(c);
    }
    if (cells.size() == 1)
      cells.assign(3, cells[0]);
    if (cells.size() < 2 || cells.size() > 3)
      cells.clear();
  }
  const size_t n = cells.size();
  if (n > 0) {
    mesh.emplace(fvm::createCartesianGrid(std::vector<double>(n, -1.0),
                                          std::vector<double>(n, 1.0), cells));
    name = (n == 2 ? "grid " : "box ") + meshArg;
  } else if (!meshArg.empty()) {
    try {
      mesh.emplace(Flim::loadVolumeMesh(meshArg, 32));
      name = fields::fs::path(meshArg).filename().string();
    } catch (const std::exception &e) {
      std::cerr << e.what() << std::endl;
      return EXIT_FAILURE;
    }
  }

  fields::App app(api, std::move(mesh), name);
  if (n == 0 && !meshArg.empty())
    app.meshPath = meshArg;

  // Once ImGui exists, before its first frame
  api.defer([&app, scriptArg] {
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = "fields_layout.ini";
    fields::loadFonts();
    fields::applyTheme(app.darkTheme);
    // [Fields][Settings] section of the ini file: the theme
    ImGuiSettingsHandler handler;
    handler.TypeName = "Fields";
    handler.TypeHash = ImHashStr("Fields");
    handler.UserData = &app;
    handler.ReadOpenFn = [](ImGuiContext *, ImGuiSettingsHandler *, const char *) -> void * {
      return reinterpret_cast<void *>(1);
    };
    handler.ReadLineFn = [](ImGuiContext *, ImGuiSettingsHandler *h, void *, const char *line) {
      int dark;
      if (std::sscanf(line, "DarkTheme=%d", &dark) == 1)
        static_cast<fields::App *>(h->UserData)->setDarkTheme(dark != 0);
    };
    handler.WriteAllFn = [](ImGuiContext *, ImGuiSettingsHandler *h, ImGuiTextBuffer *out) {
      out->appendf("[Fields][Settings]\nDarkTheme=%d\n\n",
                   int(static_cast<fields::App *>(h->UserData)->darkTheme));
    };
    ImGui::AddSettingsHandler(&handler);
    if (!scriptArg.empty())
      app.openScript(scriptArg);
  });

  // FIELDS_SCRIPT="x v <C-Space> :colormap <Esc>": key events fed to ImGui,
  // one token every 15 frames, for automated checks (":" prefix types text)
  std::vector<std::string> script;
  if (const char *s = std::getenv("FIELDS_SCRIPT")) {
    std::istringstream in(s);
    for (std::string token; in >> token;)
      script.push_back(token);
  }
  size_t scriptPos = 0;
  int frameCount = 0;
  auto feed = [&] {
    ImGuiIO &io = ImGui::GetIO();
    if (++frameCount % 15 == 1) { // release what the previous token pressed
      for (ImGuiKey k : {ImGuiMod_Ctrl, ImGuiKey_Space, ImGuiKey_Escape,
                         ImGuiKey_Enter, ImGuiKey_DownArrow, ImGuiKey_CapsLock})
        io.AddKeyEvent(k, false);
      return;
    }
    if (frameCount < 60 || frameCount % 15 != 0 || scriptPos >= script.size())
      return;
    const std::string t = script[scriptPos++];
    if (t == "<C-Space>") {
      io.AddKeyEvent(ImGuiMod_Ctrl, true);
      io.AddKeyEvent(ImGuiKey_Space, true);
    } else if (t == "<Esc>")
      io.AddKeyEvent(ImGuiKey_Escape, true);
    else if (t == "<CR>")
      io.AddKeyEvent(ImGuiKey_Enter, true);
    else if (t == "<Space>")
      io.AddInputCharacter(' ');
    else if (t == "<Caps>")
      io.AddKeyEvent(ImGuiKey_CapsLock, true);
    else if (t == "<Down>")
      io.AddKeyEvent(ImGuiKey_DownArrow, true);
    else if (t.rfind("<wait", 0) == 0)
      frameCount -= 15 * std::atoi(t.c_str() + 5);
    else
      io.AddInputCharactersUTF8((t[0] == ':' && t.size() > 1 ? t.substr(1) : t).c_str());
  };

  return api.run([&](float deltaTime) {
    if (!script.empty())
      feed();
    app.frame(deltaTime);
  });
}
