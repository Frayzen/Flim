#pragma once

// Interactive mesh functions, with a ParaView like layout and vim like
// keyboard control. See README.md ("Mesh functions").
#include "api/flim_api.hh"
#include "api/fvm/field_view.hh"
#include "api/scene.hh"
#include "fvm/expr/compiler.hh"
#include "fvm/expr/evaluator.hh"
#include "fvm/expr/script.hh"
#include "fvm/mesh/mesh.hh"
#include <array>
#include <filesystem>
#include <functional>
#include <imgui.h>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fields {

namespace fs = std::filesystem;

// ------------------------------------------------------------------ theme --

void loadFonts();
bool capsRemappedToEscape();
void applyTheme(bool dark);
// Background of the render view for a theme (sRGB)
void themeClearColor(bool dark, float out[3]);
ImFont *monoFont();
// sRGB color for draw lists / widgets (the swap chain is sRGB)
ImU32 srgb(float r, float g, float b, float a = 1.0f);
ImVec4 srgbV(float r, float g, float b, float a = 1.0f);
// Same colormaps as the shaders, t in [0, 1], sRGB
ImVec4 colormap(int map, float t);
extern const char *colormapNames[3];

// ------------------------------------------------------------------ world --

// Everything that depends on the current mesh
struct World {
  std::string name;
  fvm::Mesh mesh;
  fvm::Evaluator evaluator;
  Flim::FieldView view;
  std::array<double, 3> lo, hi;
  double diagonal = 1;

  World(Flim::Scene &scene, fvm::Mesh m, std::string name);
};

// --------------------------------------------------------------- programs --

struct FunctionInfo {
  std::string name;
  std::optional<fvm::Location> location; // nullopt: single value
  size_t amountParams = 0;
  int line = 0;
};

// The script being edited and its run. The viewer shows what the script
// exports: one entry per export name, one frame per exported time.
class Program {
public:
  std::string source;
  // The export the user picked: shown again as soon as it exists (the script
  // restarts at every edit, and a name can vanish while typing)
  std::string preferredName;
  std::string mainName;
  std::vector<fvm::Diagnostic> diagnostics; // parse errors
  std::vector<FunctionInfo> functions;
  std::vector<std::string> fieldNames; // declared fields
  std::unique_ptr<fvm::Runtime> runtime;
  bool paused = false;
  // Edits run the script again once it has been run (Run / Enter): it does
  // not start by itself when the app opens or a script is loaded
  bool autoRun = false;
  double runMs = 0;       // spent running the current run
  size_t revision = 0;    // bumped when a new run starts
  double lastDisplayMs = 0;

  void setEvaluator(const fvm::Evaluator &evaluator);
  // Parses the source and starts a new run (after a short delay, so that a
  // run does not start at every key typed)
  void recompile(double delaySeconds = 0.0);
  void restart() { recompile(); }
  // Runs for about budgetMs; true when the exports changed
  bool advance(double budgetMs);
  bool running() const;
  bool started() const { return runtime && runtime->statementsRun() > 0; }
  bool finished() const { return runtime && runtime->finished(); }
  std::optional<fvm::Diagnostic> runtimeError() const;

  // Export names, in order of first export
  std::vector<std::string> exportNames() const;
  // An export, or a field of the script that is not exported (debug: its
  // current values, as a single frame)
  const fvm::Export *find(const std::string &name) const;
  bool isExported(const std::string &name) const;
  // Fields of the script that are not exported, with values
  std::vector<std::string> debugFields() const;
  const fvm::Export *mainExport() const { return find(mainName); }
  void selectMain(const std::string &name);
  // Picks the displayed export again after the exports changed
  void updateMain();
  const FunctionInfo *function(const std::string &name) const;

private:
  const fvm::Evaluator *evaluator = nullptr;
  double startAt = 0;              // ImGui time at which the run starts
  std::vector<std::string> order;  // export names, first seen first
  size_t seenRevision = size_t(-1);
  mutable std::map<std::string, fvm::Export> debug;
};

// ---------------------------------------------------------------- actions --

// Everything the user can do, reachable from the menus, the command palette
// and (for most of them) a vim like key sequence.
struct Action {
  std::string category;
  std::string label;
  std::string keys; // e.g. "x", "gc", "<C-o>" (display and dispatch)
  std::function<void()> run;
  std::function<bool()> checked; // toggles
  std::function<bool()> enabled;
  // Actions taking a value open a prompt in the palette
  std::string prompt;
  std::function<std::string()> defaultValue;
  std::function<void(const std::string &)> runWith;
};

inline Action makeAction(std::string category, std::string label,
                         std::string keys, std::function<void()> run,
                         std::function<bool()> checked = nullptr) {
  Action a;
  a.category = std::move(category);
  a.label = std::move(label);
  a.keys = std::move(keys);
  a.run = std::move(run);
  a.checked = std::move(checked);
  return a;
}

enum class Mode { Normal, Insert, Palette };

// ---------------------------------------------------------------- the app --

class App {
public:
  // Without a mesh until one is generated or loaded
  App(Flim::FlimAPI &api, std::optional<fvm::Mesh> mesh, std::string name);
  void frame(float deltaTime);

  // --- state -------------------------------------------------------------
  Flim::FlimAPI &api;
  Flim::Scene &scene;
  std::unique_ptr<World> world; // null: no mesh yet
  Program program;
  // Display settings, kept while there is no mesh
  Flim::FieldDisplaySettings noMeshSettings;
  Flim::FieldDisplaySettings &settings() {
    return world ? world->view.settings : noMeshSettings;
  }

  // Time: the frames of the displayed export
  size_t step = 0;        // displayed frame
  double shownTime = 0;   // its time (kept when switching export)
  bool followRun = true;  // show the newest frames while the script runs
  bool playing = false;   // t to play
  bool loop = true;
  float playbackRate = 30; // frames per second
  double playAccumulator = 0;

  // Mesh loader
  int loaderSource = 0; // 0 box, 1 file
  int boxDimension = 3; // 2: planar grid in z = 0
  int boxCells[3] = {20, 20, 20};
  float boxMin[3] = {-1, -1, -1}, boxMax[3] = {1, 1, 1};
  int voxelResolution = 32;
  std::string meshPath;
  std::string loaderError;
  fs::path browseDir = fs::current_path();

  // UI
  Mode mode = Mode::Normal;
  bool showPanels = true;
  bool showLegend = true;
  bool showAxes = true;
  bool showHelp = false;
  // GLFW reports keys by physical position, so an XKB remap such as
  // caps:swapescape still arrives as Caps Lock: treat it as Escape then
  bool capsAsEscape = capsRemappedToEscape();
  bool darkTheme = false; // saved in fields_layout.ini
  void setDarkTheme(bool dark);
  bool escapePressed() const;
  bool showSyntax = false;
  bool focusEditor = false;
  bool resetLayout = false;
  std::array<bool, 6> panelOpen{true, true, true, true, true, true};
  std::string pending; // keys typed so far
  double pendingTime = 0;
  std::string message;
  double messageTime = -100;
  int axisView = 0; // last axis view (1..6 = +x -x +y -y +z -z), 0 none

  // --- actions -----------------------------------------------------------
  std::vector<Action> actions;
  void registerActions();
  void execute(const Action &action);
  void handleKeys();
  void notify(const std::string &text);

  // --- palette -----------------------------------------------------------
  enum class PaletteMode { Commands, Files, Scripts, Prompt };
  bool paletteOpen = false;
  bool paletteFocus = false;
  PaletteMode paletteMode = PaletteMode::Commands;
  std::string paletteFilter;
  int paletteSelection = 0;
  const Action *promptAction = nullptr;
  Action promptStorage;
  std::string promptValue;
  fs::path paletteDir;
  void openPalette(PaletteMode m = PaletteMode::Commands);
  void closePalette();
  void drawPalette();
  void drawHelp();
  std::vector<Action> dynamicActions();

  // --- panels ------------------------------------------------------------
  void drawMenuBar();
  void drawToolbar();
  void drawStatusBar();
  void drawDockspace();
  void drawPipeline();
  void drawProperties();
  void drawInformation();
  void drawFunctions();
  void drawTime();
  void drawViewPanel();
  void drawViewportOverlay();
  void drawLoader();
  ImVec2 viewPos, viewSize; // central node, screen pixels

  // --- operations --------------------------------------------------------
  void switchMesh(fvm::Mesh mesh, std::string name);
  void loadMesh(const std::string &path);
  void generateBox();
  void sourceChanged();
  void refreshDisplay();   // uploads the displayed frame
  // Color range over all the frames, scanned a few per frame
  struct TimeRangeKey {
    size_t revision = 0;
    std::string name;
    int component = 0;
    bool operator==(const TimeRangeKey &) const = default;
  };
  TimeRangeKey timeRangeKey;
  size_t timeRangeNext = 0; // next frame to scan
  size_t timeRangeExports = 0; // exports revision scanned
  void scanTimeRange(double budgetMs);
  void redisplay();        // display settings changed only
  size_t lastStep() const; // last frame of the displayed export
  size_t frameCount() const;
  void goToStep(size_t n);
  void goToTime(double t);
  void runScript();        // restart from the top
  // Script files (the editor's content)
  std::string scriptPath;
  fs::path scriptDir;
  void openScript(const std::string &path);
  void saveScript(const std::string &path);
  void openSaveAs(); // prompt for the file
  void togglePause();
  // Value of a single valued export at the shown time
  std::optional<fvm::Val> singleValue(const fvm::Export &e) const;
  void selectFunction(int delta);

  // Camera
  void viewFromAxis(int axisView);
  void toggle2D();
  void resetCamera();
  void isometricView();
  void fitCamera(const Eigen::Vector3f &direction);
  // The fit follows the size of the render view (docking settles over the
  // first frames, panels get resized) until the camera is moved
  Eigen::Vector3f lastFitDirection = -Eigen::Vector3f::UnitZ();
  ImVec2 fitViewSize{0, 0};
  Eigen::Vector3f fitPosition = Eigen::Vector3f::Zero();
  float fitOrthoScale = 0, fitYaw = 0, fitPitch = 0;
  bool fitActive = false;

  bool needsDisplay = true;
};

std::string formatKeys(const std::string &keys);
fs::path scriptsFolder(); // res/ with the demo scripts

} // namespace fields
